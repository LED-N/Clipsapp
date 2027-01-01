#include "studio.h"
#include "core/i18n.h"
#include "markup.h"
#include "capture_thumbnail.h"
#include "core/game_identity.h"
#include "core/variant.h"
#include "platform/game_detection.h"
#include "ui/theme.h"
#include "ui/clip_feedback.h"
#include "ui/file_drag.h"
#include <QScopedValueRollback>
#include <QtConcurrent/QtConcurrentRun>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileIconProvider>
#include <QJsonArray>
#include <QMimeData>
#include <QProcess>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QScreen>
#include <QSGRendererInterface>
#include <QStorageInfo>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

// This is a static library. Keep the Qt-generated cache loader reachable
// from both the executable and the test runner when linking with MinGW.
void includeStudioCache() {
    static const bool loaded=[] { Q_INIT_RESOURCE(qmlcache_clipsapp_quick); return true; }();
    Q_UNUSED(loaded);
}

namespace clipsapp::quick {
QVariantMap themeData(const ThemeSettings& settings) {
    const auto c = themeFromSettings(settings);
    return {{"style",c.base},{"background",c.background.name()},{"accent",c.accent.name()},{"text",c.text.name()},
            {"end",(c.windowGradient ? c.windowEnd : c.background).name()},{"duo",(c.accentGradient ? c.accentEnd : c.accent).name()},
            {"landscape",c.windowGradient},{"buttons",c.accentGradient},{"angle",c.angle}};
}
QVariantMap diskInfo(const QString& path) {
    QStorageInfo disk(path);
    const auto bytes = std::max<qint64>(0,disk.bytesAvailable()), total = std::max<qint64>(0,disk.bytesTotal());
    return {{"available",bytes},{"free",total ? QString::number(qRound64(bytes/1.e9))+trText(" Go") : QString("—")},
        {"total",total},{"used",total ? std::clamp(1.0-double(bytes)/total,0.,1.) : 0.},
        {"root",QDir::toNativeSeparators(disk.rootPath())},{"folder",QDir::toNativeSeparators(path)},
        {"shots",QDir::toNativeSeparators(screenshotsDirectory(path))}};
}
Studio::Studio(const QString& directory, bool isolated, ClipTrashOperation trash, CaptureBackendFactory isolatedSource)
    : m_index(directory), m_art(new Art(m_index)), m_clips(m_index,false,this), m_shots(m_index,true,this),
      m_isolated(isolated), m_canCapture(!isolated || bool(isolatedSource)), m_directory(directory), m_store(directory),
      m_config(AppConfig::defaults()), m_trash(std::move(trash)),
      // Isolated windows can only record an explicitly injected source. Neither
      // the packaged smoke check nor a test can fall back to the real desktop.
      m_replay(nullptr,isolated ? std::move(isolatedSource) : CaptureBackendFactory(createCaptureBackend)) {
    m_firstLaunch = !QFile::exists(m_store.filePath());
    m_store.load(m_config,m_error);
    auto& language=UiLanguage::instance();
    language.select(m_config.language=="en");
    rootContext()->setContextProperty("i18n",&language);
    if (m_isolated && m_firstLaunch) {
        m_config.libraryPath=QDir(m_directory).filePath("Media");
        QDir().mkpath(m_config.libraryPath);
    }
    m_saved = m_config;
    declareGames(m_saved.replayGames);
    applyShellPalette(themeFromSettings(m_config.theme));
    setTitle(appName());
    setIcon(appIcon());
    setColor(themeFromSettings(m_config.theme).background);
    setFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowMinMaxButtonsHint | Qt::WindowSystemMenuHint |
             (m_isolated ? Qt::Tool | Qt::WindowDoesNotAcceptFocus : Qt::WindowFlags()));
    setResizeMode(QQuickView::SizeRootObjectToView);
    const auto screen = QGuiApplication::primaryScreen();
    const auto room = screen ? screen->availableGeometry() : QRect(0,0,1600,1000);
    if (m_isolated) setMinimumSize({980,650});
    else setMinimumSize(QSize(980,650).boundedTo(room.size()));
    resize(m_isolated ? QSize(1600,1000) : QSize(1600,1000).boundedTo(room.size()-QSize(40,40)).expandedTo(minimumSize()));
    setPosition(m_isolated ? QPoint(-28000,-28000) : room.center()-QPoint(width()/2,height()/2));
    setPersistentSceneGraph(false);
    setPersistentGraphics(false);
    const QDir application(QCoreApplication::applicationDirPath());
    const auto deployed = application.filePath("runtime/qml");
    if (QDir(deployed).exists()) engine()->addImportPath(deployed);
    else if (const auto dev=application.absoluteFilePath("../../.tools/qml"); QDir(dev).exists()) engine()->addImportPath(dev);
    engine()->addImageProvider("art",m_art);
    rootContext()->setContextProperty("studio",this);
    rootContext()->setContextProperty("clips",&m_clips);
    rootContext()->setContextProperty("shots",&m_shots);
    static const int thumbnailType=qmlRegisterType<CaptureThumbnail>("Clipsapp",1,0,"CaptureThumbnail");
    Q_UNUSED(thumbnailType);
    static const int frameType=qmlRegisterType<FrameItem>("Clipsapp",1,0,"FrameItem");
    Q_UNUSED(frameType);
    static const int revealType=qmlRegisterType<SoftwareReveal>("Clipsapp",1,0,"SoftwareReveal");
    Q_UNUSED(revealType);
    static const int penType=qmlRegisterType<PenLayer>("Clipsapp",1,0,"PenLayer");
    Q_UNUSED(penType);
    static const int layerType=qmlRegisterType<ReelLayer>("Clipsapp",1,0,"ReelLayer");
    Q_UNUSED(layerType);
    setDenoiseFolder(QDir(m_directory).filePath("cache/denoise"));
    m_deck=new Playback(m_index,m_saved,this,!m_isolated);
    rootContext()->setContextProperty("deck",m_deck);
    connect(&m_clips,&Shelf::selectionChanged,this,[this]{if (!m_filesBusy) m_deck->select(m_clips.single());});
    connect(m_deck,&Playback::failed,this,[this](const QString& detail){toast(trText("Montage"),detail,"warn");});
    connect(m_deck,&Playback::metadataChanged,this,[this](const QString& path){m_clips.refresh({path});},Qt::QueuedConnection);
    connect(m_deck,&Playback::volumeChanged,this,[this]{m_config.playbackVolume=m_saved.playbackVolume=m_deck->volume();});
    m_work=new Work(*this);
    m_table=new PackingList(m_clips,this);
    rootContext()->setContextProperty("work",m_work);
    rootContext()->setContextProperty("webShare",&m_work->webShare());
    rootContext()->setContextProperty("packing",m_table);
    setupConfig();
    setupShots();
    setupFiles();
    setupReplay();
    setupDiagnostics();
    setupLibrary();
    setupSkimming();
}
Studio::~Studio() {
    m_armed=false; m_quitting=true;
    // QWindow's base destructor hides a still-visible window *after* our
    // members have died. Its visibility handlers use the library, the tray
    // and ReplayEngine's history worker. Detach them before that can happen,
    // and release the scene while the QML bindings and services still exist.
    disconnect(this,&QWindow::visibilityChanged,this,nullptr);
    hide();
    endSkim();
    if (m_region) delete m_region.data();
    if (m_alert) delete m_alert.data();
    if (m_tray) { m_tray->hide(); m_tray->setContextMenu(nullptr); }
    disconnect(&m_replay,nullptr,this,nullptr);
    m_watcher.watch({});
    m_index.cache.setActive(false);
    // Normal quits wait for the grace period in finishQuit(). If the host
    // destroys the window directly, drain the writer before its watcher dies.
    m_binTimer.stop();
    if (m_annotationTask) {
        disconnect(m_annotationTask,nullptr,this,nullptr);
        m_annotationTask->waitForFinished();
        const auto result=m_annotationTask->future().takeResult();
        if (!result.saved.backup.isEmpty()) m_pendingOriginals.append(result.saved);
    }
    disconnect(&m_task,nullptr,this,nullptr);
    if (m_task.isRunning()) m_task.waitForFinished();
    if (!m_pendingOriginals.isEmpty()) {
        QStringList restored;
        const auto errors=finishShotEdits(m_pendingOriginals,m_undoRequested,restored);
        for (const auto& error:errors) qWarning().noquote()<<error;
    }
    // Drop bindings while their C++ context and the image provider are alive.
    setSource({});
    delete m_table; m_table=nullptr;
    delete m_work; m_work=nullptr;
    delete m_deck; m_deck=nullptr;
    delete m_prefs; m_prefs=nullptr;
    m_replay.stop();
}
bool Studio::initialize() {
    includeStudioCache();
    if (m_isolated) connect(engine(),&QQmlEngine::warnings,this,[this](const QList<QQmlError>& issues) {
        for (const auto& issue:issues) if (m_qmlIssues.size()<30) m_qmlIssues.append(issue.toString());
    });
    setSource(QUrl("qrc:/Studio/Main.qml"));
    if (status()!=QQuickView::Ready || !rootObject()) {
        for (const auto& issue : errors()) qCritical().noquote() << issue.toString();
        return false;
    }
    // Load component definitions, never hidden pages. Skip speculative work
    // when recording, in the tray, or during a live export.
    auto* warm=new QTimer(this);
    auto* trim=new QTimer(this);
    warm->setSingleShot(true);
    trim->setSingleShot(true);
    connect(warm,&QTimer::timeout,this,[this] {
        if (!isVisible() || visibility()==QWindow::Minimized || m_capture.value("busy").toBool() ||
            m_work->running() || m_deck->playing() || m_firstLaunch) return;
        for (const auto* page : {"Editor","Settings","CaptureSettings"}) {
            auto* entry=new QQmlComponent(engine(),engine());
            connect(entry,&QQmlComponent::statusChanged,entry,[entry](QQmlComponent::Status status) {
                if (status==QQmlComponent::Ready || status==QQmlComponent::Error) entry->deleteLater();
            });
            entry->loadUrl(QUrl(QStringLiteral("qrc:/Studio/%1.qml").arg(QString::fromLatin1(page))),QQmlComponent::Asynchronous);
        }
    });
    connect(trim,&QTimer::timeout,this,[this] {
        if (m_quitting || (isVisible() && visibility()!=QWindow::Minimized)) return;
        engine()->collectGarbage();
        engine()->trimComponentCache();
    });
    connect(this,&QWindow::visibilityChanged,this,[warm,trim](QWindow::Visibility v) {
        if (v==QWindow::Hidden || v==QWindow::Minimized) {
            warm->stop();
            trim->start(1250);
        } else {
            trim->stop();
            warm->start(620);
        }
    });
    setupMemoryRest();
    setupDistribution();
    if (!m_isolated) runtime();
    if (!m_error.isEmpty()) toast(trText("Réglages illisibles"),m_error,"warn");
    else if (!m_index.error.isEmpty()) toast(trText("Bibliothèque"),m_index.error,"warn");
    return true;
}
bool Studio::software() const { return rendererInterface()->graphicsApi()==QSGRendererInterface::Software; }
QString Studio::library() const { return QDir::toNativeSeparators(m_saved.libraryPath); }
QVariantMap Studio::options() const { return m_options; }
QVariantMap Studio::profileData() const { return m_profile; }
int Studio::motion() const {
    if (m_config.motion) return m_config.motion;
#ifdef Q_OS_WIN
    BOOL enabled = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&enabled,0) && !enabled) return 3;
#endif
    return 1;
}
void Studio::windowAction(const QString& action) {
    if (m_isolated) return;
    if (action=="move") startSystemMove();
    else if (action=="min") showMinimized();
    else if (action=="max") visibility()==QWindow::Maximized ? showNormal() : showMaximized();
    else if (action=="close") close();
    else if (action=="full") showFullScreen();
    else if (action=="normal") showNormal();
}
void Studio::startResize(int edges) { if (visibility()==QWindow::Windowed) startSystemResize(Qt::Edges::fromInt(edges)); }
void Studio::previewNotification() {
    if (!m_config.clipSavedNotification) { toast(trText("Notifications désactivées")); return; }
    message(trText("Clip sauvegardé"),trText("Nova Strike   ·   30 s   ·   90 Mo"),"logo",{},{},true);
}
void Studio::notice(const QString& title, const QString& body, const QString& icon) { toast(title,body,icon); }
void Studio::toast(const QString& title, const QString& body, const QString& icon, const QString& action, std::function<void()> callback) {
    m_notificationAction=std::move(callback);
    emit notified(title,body,icon,action,++m_message);
}
void Studio::acceptNotice(int id) {
    if (id!=m_message || !m_notificationAction) return;
    auto fn=std::exchange(m_notificationAction,{});
    fn();
}
void Studio::logoReward() {
    if (!m_isolated && m_saved.clipSavedSound && m_saved.clipSavedSoundVolume>0)
        playClipSavedSound("Signature",m_saved.clipSavedSoundVolume);
}
void Studio::orderLibrary(bool games,const QStringList& order) {
    auto sorted=order;
    sorted.removeDuplicates();
    if (games) m_saved.gameOrder=m_config.gameOrder=sorted;
    else m_saved.shortcutOrder=m_config.shortcutOrder=sorted;
    persist();
    syncConfig();
}
void Studio::persist() {
    QString error;
    if (m_error.isEmpty() && !m_store.save(m_saved,error)) toast(trText("Choix non enregistré"),error,"warn");
}
void Studio::setupLibrary() {
    m_clips.setGrid(m_saved.clipsView!="list"); m_shots.setGrid(m_saved.screenshotsView!="list");
    const auto remember=[this] {
        m_config.clipsView=m_saved.clipsView=m_clips.grid()?"grid":"list";
        m_config.screenshotsView=m_saved.screenshotsView=m_shots.grid()?"grid":"list";
        persist();
    };
    connect(&m_clips,&Shelf::viewChanged,this,remember);
    connect(&m_shots,&Shelf::viewChanged,this,remember);
    m_settle.setSingleShot(true); m_settle.setInterval(580);
    connect(&m_settle,&QTimer::timeout,this,&Studio::refresh);
    connect(&m_watcher,&FolderWatcher::changed,this,[this](const QStringList& paths) {
        if (paths.isEmpty()) m_settle.start();
        for (const auto& path : paths) {
            if (!m_writing.isEmpty() && samePath(QDir(m_saved.libraryPath).filePath(path),m_writing)) continue;
            const auto ext = QFileInfo(path).suffix().toLower();
            if (ext.isEmpty() || isImageFile(path) || QStringList{"mp4","webm","mkv","mov","avi"}.contains(ext)) {
                m_settle.start(); break;
            }
        }
    });
    connect(&m_scan,&QFutureWatcher<LibraryResult>::finished,this,[this] {
        m_scanning=false;
        const bool again=std::exchange(m_rescan,false);
        const auto result=m_scan.result();
        if (result.root==m_saved.libraryPath && !m_filesBusy) {
            m_library=result;
            if (!m_writing.isEmpty()) m_library.videos.clips.removeIf([this](const ClipEntry& clip){return samePath(clip.path,m_writing);});
            // A capture may have been committed while this walk was underway.
            // Keep its reveal request for the scan that actually includes it.
            m_clips.replace(m_library.videos.clips,again?QStringList{}:std::exchange(m_wantedClips,{}));
            // A rename can fail or classification can keep the same path.
            // In either case selectionChanged will not fire, but the file
            // operation had to close the decoder before acquiring the file.
            if (!again && m_clips.single() && m_deck->path().isEmpty()) m_deck->select(m_clips.single());
            m_shots.replace(m_library.images.clips,again?QStringList{}:std::exchange(m_wantedShots,{}));
            matchLibraryGames();
            emit diskChanged();
            if (!m_library.videos.warning.isEmpty()) toast(trText("Bibliothèque"),m_library.videos.warning,"warn");
            else if (!m_library.images.warning.isEmpty()) toast(trText("Captures"),m_library.images.warning,"warn");
        }
        if (again) refresh();
    });
    connect(this,&QWindow::visibilityChanged,this,[this](QWindow::Visibility v) {
        const bool background=v==QWindow::Hidden || v==QWindow::Minimized;
        m_index.cache.setBackground(background);
        m_replay.setWindowMode(v==QWindow::Hidden?CaptureWindow::Tray:v==QWindow::Minimized?CaptureWindow::Minimized:CaptureWindow::Visible);
        if (background) { endSkim(); releaseResources(); }
    });
    refresh();
}
void Studio::refresh() {
    if (m_filesBusy) { m_rescan=true; return; }
    if (m_scanning) { m_rescan=true; return; }
    m_scanning=true;
    m_settle.stop();
    const auto path=m_saved.libraryPath;
    m_watcher.watch(path);
    m_scan.setFuture(QtConcurrent::run([path]{
        LibraryResult result;
        result.root=path;
        scanCollections(path,result.videos,result.images,result.shares);
        result.disk=diskInfo(path);
        return result;
    }));
}
QString Studio::cornerSource(const QUrl& source,qreal aspect,qreal corner,qreal zoom) const {
    if (source.isEmpty()) return {};
    return QString("image://art/round/%1/%2/%3/%4").arg(qRound(1024*std::clamp(aspect,.01,100.)))
           .arg(qRound(1024*corner)).arg(qRound(1024*zoom))
           .arg(QString::fromLatin1(source.toEncoded().toBase64(QByteArray::Base64UrlEncoding)));
}
QString Studio::url(const QString& path) const { return QUrl::fromLocalFile(path).toString(); }
void Studio::reveal(const QString& path) {
    const QFileInfo file(path);
    if (file.isDir()) { QDesktopServices::openUrl(QUrl::fromLocalFile(file.absoluteFilePath())); return; }
#ifdef Q_OS_WIN
    if (file.isFile() && QProcess::startDetached("explorer.exe",{"/select,",QDir::toNativeSeparators(file.absoluteFilePath())})) return;
#endif
    QDesktopServices::openUrl(QUrl::fromLocalFile(file.absolutePath()));
}
void Studio::favorite(const QStringList& paths, bool starred) {
    if (paths.isEmpty()) return;
    QString error;
    if (!m_index.labels.setFavorites(paths,starred,error)) { toast(trText("Favoris non enregistrés"),error,"warn"); return; }
    (isImageFile(paths.first())?m_shots:m_clips).refresh(paths);
}
void Studio::protect(const QStringList& paths, bool locked) {
    if (paths.isEmpty()) return;
    const auto previous=m_index.locked;
    for (const auto& path : paths) { if (locked) m_index.locked.insert(path); else m_index.locked.remove(path); }
    if (!m_index.saveMarks()) { m_index.locked=previous; toast(trText("Protection non enregistrée"),trText("Vérifiez le disque."),"warn"); return; }
    (isImageFile(paths.first())?m_shots:m_clips).refresh(paths);
    toast(locked?trText("Protection activée"):trText("Protection retirée"),{},locked?"lock":"unlocked",trText("Annuler"),[this,previous,paths]{
        for (const auto& path: paths) { if (previous.contains(path)) m_index.locked.insert(path); else m_index.locked.remove(path); }
        m_index.saveMarks();
        (isImageFile(paths.first())?m_shots:m_clips).refresh(paths);
    });
}
void Studio::dragFiles(const QStringList& paths) {
    if (paths.isEmpty() || m_draggingFiles || m_stopping || m_filesBusy) return;
    QStringList visible;
    for (const auto& path:paths) if (known(path) && !m_pending.contains(path)) visible.append(path);
    const auto files=existingFileUrls(visible);
    if (files.isEmpty()) { toast(trText("Fichier indisponible"),{},"warn"); return; }
    QScopedValueRollback guard(m_draggingFiles,true);
    emit fileDragStarted(files);
    if (!m_isolated) startWindowDrag(this,files);
}
void Studio::copy(const QStringList& paths, bool pixels) {
    if (paths.isEmpty()) return;
    if (pixels) {
        QImage image(paths.first());
        if (image.isNull()) { toast(trText("Image illisible"),{},"warn"); return; }
        QApplication::clipboard()->setImage(image);
    } else {
        const auto urls=existingFileUrls(paths);
        if (urls.isEmpty()) { toast(trText("Fichier indisponible"),{},"warn"); return; }
        auto* data = new QMimeData; data->setUrls(urls);
        QApplication::clipboard()->setMimeData(data);
    }
    toast(pixels?trText("Image copiée"):paths.size()>1?trText("Fichiers copiés"):trText("Fichier copié"),{},"copy");
}
}
