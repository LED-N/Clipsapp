#include "panorama.h"
#include <QFileIconProvider>
#include <QLineEdit>
#include "main_window.h"
#include "diagnostic_report.h"
#include "region_capture.h"
#include "review_pane.h"
#include <QResizeEvent>
#include "platform/gamepad.h"
#include <QScreen>
#include <QGuiApplication>
#include <QCursor>
#include "clip_editor.h"
#include "clip_feedback.h"
#include "clip_list.h"
#include "clip_viewer.h"
#include "compress_batch.h"
#include "compressor_dialog.h"
#include "compressor_page.h"
#include "delete_prompt.h"
#include "discord_batch.h"
#include "library_page.h"
#include "onboarding_page.h"
#include "replay_strip.h"
#include "screenshot_editor.h"
#include "image_viewer.h"
#include "whats_new.h"
#include "settings_page.h"
#include "thumbnail_cache.h"
#include "update_service.h"
#include "widgets.h"
#include "core/app_log.h"
#include "core/diagnostic.h"
#include "capture/history.h"
#include <QStandardPaths>
#include "core/game_identity.h"
#include "core/variant.h"
#include "platform/folder_watch.h"
#include "platform/game_detection.h"
#include "platform/login_start.h"
#include "platform/start_menu.h"
#include "platform/system_info.h"
#include "platform/system_load.h"
#include "media/clip_reader.h"
#ifdef Q_OS_WIN
#include "platform/windows_monitors.h"
#include "platform/windows_video.h"
#endif
#include <QApplication>
#include <QKeySequenceEdit>
#include <QSaveFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QDateTime>
#include <QClipboard>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QJsonObject>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QProcess>
#include <QRegularExpression>
#include <QShortcut>
#include <QStackedWidget>
#include <QStorageInfo>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <utility>

namespace clipsapp {
namespace {
const QString unclassified = QStringLiteral("Non classé");
// One page of the narrow side bar: its icon above its name.
class NavButton final : public QPushButton {
public:
    NavButton(const QString& iconName, const QString& text) : QPushButton(text), m_icon(iconName) { setCheckable(true); setAttribute(Qt::WA_Hover); setCursor(Qt::PointingHandCursor); setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed); }
    void stretch(bool wide){ setFixedSize(wide ? QSize(176,44) : QSize(76,72)); }
    void setNote(const QString& note, bool dot = false) { if (note == m_note && dot == m_dot) return; m_note = note; m_dot = dot; update(); }
    QSize sizeHint() const override { return {74, 70}; }
    QSize minimumSizeHint() const override { return {74, 70}; }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this); painter.setRenderHint(QPainter::Antialiasing); const bool on = isChecked(), over = underMouse() && isEnabled();
        const QColor color=on?tk::accent:over?tk::text:tk::text2;
        if(on && !property("movingPill").toBool())motion::highlight(painter,QRectF(rect()).adjusted(1,1,-1,-1));
        else if(over&&!on){painter.setBrush(tk::raised);painter.setPen(Qt::NoPen);painter.drawRoundedRect(rect().adjusted(1,1,-1,-1),18,18);}
        if(width()>100) {
            painter.setPen(on?tk::accent:color); painter.setFont(uiFont(14,on?QFont::DemiBold:QFont::Medium));
            painter.drawText(rect().adjusted(42,0,-12,0),Qt::AlignVCenter|Qt::AlignLeft,text());
            paintIcon(painter,m_icon,QRectF(13,13,18,18),on?tk::accent:color);
            if (!m_note.isEmpty()) { painter.setPen(m_dot?tk::info:tk::text2); painter.setFont(uiFont(12)); painter.drawText(rect().adjusted(0,0,-10,0),Qt::AlignRight|Qt::AlignVCenter,m_note); }
            return;
        }
        paintIcon(painter, m_icon, QRectF((width() - 23) / 2.0, 15, 23, 23), color);
        painter.setFont(uiFont(12, QFont::DemiBold)); painter.setPen(color); painter.drawText(QRectF(0, 43, width(), 18), Qt::AlignCenter, text());
        // Something under way behind this page: a dot beside its icon, the figure in its tip.
        if (m_dot) { painter.setPen(Qt::NoPen); painter.setBrush(tk::info); painter.drawEllipse(QRectF(width() / 2.0 + 9, 8, 6, 6)); }
    }
private:
    QString m_icon, m_note; bool m_dot = false;
};
NavButton* nav(QWidget* widget) { return static_cast<NavButton*>(widget); }
// The logo at the top of the side bar; a trial copy says what it is under it.
class RailLogo final : public QWidget {
public:
    RailLogo() { setObjectName("studio-logo"); setFixedHeight(58); setToolTip(appName()); }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        if(width()>100) {
            paintLogo(painter,QRectF(12,9,38,38)); painter.setPen(tk::text); painter.setFont(uiFont(19,QFont::Bold));
            painter.drawText(59,25,"Clipsapp"); painter.setFont(uiFont(11,QFont::DemiBold)); painter.setPen(tk::accent);
            painter.drawText(59,42,labBuild() ? QStringLiteral("LAB") : QStringLiteral(CLIPSAPP_VERSION)); return;
        }
        paintLogo(painter,QRectF((width()-42)/2.,1,42,42));
    }
};
// A confirmation in the application's own clothes. The safe answer has the focus.
int choose(QWidget* parent, const char* name, const QString& title, const QString& text, const QStringList& buttons, int primary, int safe) {
    ModalDialog dialog(parent, 440); dialog.setObjectName(name); dialog.setHeading(title, text, nullptr, false); dialog.body()->setContentsMargins(22, 4, 22, 12);
    int chosen = -1;
    for (int index = 0; index < buttons.size(); ++index) {
        auto* button = new Button(buttons[index], index == primary ? Button::Primary : Button::Secondary); button->setObjectName(QStringLiteral("choice-%1").arg(index)); dialog.footer()->addWidget(button);
        QObject::connect(button, &QPushButton::clicked, &dialog, [&dialog, &chosen, index] { chosen = index; dialog.accept(); });
        if (index == safe) { button->setDefault(true); button->setFocus(); }
    }
    dialog.exec(); return chosen;
}
QString firstLine(const QString& text) { return text.section('\n', 0, 0).trimmed(); }
}
MainWindow::MainWindow(QString configDirectory, QWidget* parent, ClipTrashOperation trashOperation)
    : QMainWindow(parent), m_store(configDirectory), m_labels(QDir(configDirectory).filePath("library-tags.json")), m_config(AppConfig::defaults()), m_scan(new QFutureWatcher<LibraryScan>(this)), m_trash(new QFutureWatcher<ClipTrashResult>(this)), m_shareScan(new QFutureWatcher<LibraryScan>(this)), m_rename(new QFutureWatcher<ClipRename>(this)), m_move(new QFutureWatcher<FileMoves>(this)), m_trashOperation(std::move(trashOperation)) {
    m_firstLaunch = !QFile::exists(m_store.filePath());
    m_store.load(m_config, m_loadError); m_saved = m_config; m_gameIcons.clear();declareGames(m_saved.replayGames);
    // The theme first: what is built next is drawn in its colors.
    applyColors(themeFromSettings(m_config.theme));
    QString labelsError; m_labels.load(labelsError);
    m_replay = new ReplayEngine(this); m_globalHotkey = new GlobalHotkey(this); m_batch = new DiscordBatch(this); m_compress = new CompressBatch(this, m_trashOperation); m_cache = new ThumbnailCache(this);
    m_regionHotkey = new GlobalHotkey(this, 0x4c47);
    m_shotHotkey = new GlobalHotkey(this, 0x4c44); m_recordHotkey = new GlobalHotkey(this, 0x4c45); m_markHotkey = new GlobalHotkey(this, 0x4c46); m_shotTask = new QFutureWatcher<QString>(this); m_imageScan = new QFutureWatcher<LibraryScan>(this);
    // What was read of each clip is kept beside the settings: the next launch shows it without reading the clips again.
    // The previews are shown large: they are read larger, and kept apart from the small ones.
    m_cache->setPreviewSize({320, 180}, 40960); m_cache->setBackground(true);
    m_configDirectory = configDirectory; m_cache->setStorage(QDir(configDirectory).filePath(QStringLiteral("cache/previews")));
    // The small previews of the versions before 0.9 are read no more.
    if (QDir small(QDir(configDirectory).filePath(QStringLiteral("cache/thumbnails"))); small.exists()) small.removeRecursively();
    m_folderWatch = new FolderWatcher(this); m_folderSettle = new QTimer(this); m_folderSettle->setSingleShot(true); m_folderSettle->setInterval(600);
    m_autoWatch = new QTimer(this); m_autoWatch->setInterval(3000);
    m_updates = new UpdateService(QStringLiteral(CLIPSAPP_VERSION), QCoreApplication::applicationDirPath(), this);
    setWindowTitle(appName() + QStringLiteral("[*]")); resize(1440, 900); setMinimumSize(980, 650); setWindowIcon(appIcon());
    buildTray();

    auto* root = new QWidget; setCentralWidget(root); auto* vertical = new QVBoxLayout(root); vertical->setContentsMargins(0, 0, 0, 0); vertical->setSpacing(0);
    m_strip = new ReplayStrip; auto* rail = buildRail();
    m_pages = new QStackedWidget; m_library = new LibraryPage(m_cache); m_compressor = new CompressorPage(m_cache, m_compress); m_settings = new SettingsPage(m_config, m_store.filePath()); m_editor = new ClipEditor; m_onboarding = new OnboardingPage(m_config);
    m_shots = new LibraryPage(m_cache, LibraryPage::Screenshots); m_shotEditor = new ScreenshotEditor;
    m_strip->attachSearch(m_library->searchBox(),m_shots->searchBox());
    m_library->hasDraft=[this](const QString& file){return m_editor->hasDraft(file);};
    m_library->signets=[this](const QString& file){
        if(!m_marks.contains(file))return QString();
        return QStringLiteral("Signet ")+m_markLabels.value(file).values().join(' ');
    };
    for(auto* page:{m_library,m_shots})page->gameIcon=[this](const QString& game){
        if(!m_gameIcons.contains(game)){
            QIcon found;
            const auto key=game.toLower().simplified();
            static const QHash<QString,QString> artwork{
                {"arc raiders","arc.png"},{"fortnite","fortnite.png"},{"dead by daylight","dbd.png"},
                {"ea sports fc 27","fc27.png"},{"ark survival ascended","ark.jpg"},{"ark: survival ascended","ark.jpg"}};
            if(artwork.contains(key))found=QIcon(":/games/"+artwork.value(key));
            for(const auto& exe:m_saved.replayGames)if(gameNameFromApplication(exe,{}).compare(game,Qt::CaseInsensitive)==0&&QFileInfo::exists(exe)){
                found=QFileIconProvider().icon(QFileInfo(exe));break;
            }
            m_gameIcons.insert(game,found);
        }
        return m_gameIcons.value(game);
    };
    auto* themes=new QShortcut(QKeySequence("Alt+T"),this);
    connect(themes,&QShortcut::activated,this,[this]{
        if(m_pages->currentWidget()==m_settings && m_settings->currentTab()==2){setPage(Library);return;}
        if(m_pages->currentWidget()==m_editor||m_pages->currentWidget()==m_shotEditor||m_pages->currentWidget()==m_onboarding)return;
        setPage(Settings);m_settings->showTab(2);
    });
    for (auto* page : std::initializer_list<QWidget*>{m_library, m_compressor, m_settings, m_editor, m_onboarding, m_shots, m_shotEditor}) m_pages->addWidget(page);
    m_journal=new JournalPage;m_pages->addWidget(m_journal);
    connect(m_journal,&JournalPage::navigate,this,[this](int dest){
        if(dest<0){setPage(m_previousPage);return;}
        if(dest==3||dest==7||dest==27){
            auto path=m_library->selectedPaths().value(0);
            if(path.isEmpty()&&!m_clips.isEmpty())path=m_clips.first().path;
            if(path.isEmpty()){setPage(Library);m_toasts->show(ToastHost::Info,"Aucun clip à ouvrir","Sélectionnez un clip pour découvrir le montage.");return;}
            openClip(path);
            if(dest!=3 && m_pages->currentWidget()==m_editor)m_editor->findChild<Segmented*>("editor-tabs")->setCurrentIndex(dest==27?4:2);
            return;
        }
        if(dest==6||dest==8||dest==10){setPage(Settings);m_settings->showTab(dest==8?3:dest==10?4:0);return;}
        setPage(dest==2?Screenshots:dest==5?Compressor:Library);
    });
    auto* horizontal = new QHBoxLayout; horizontal->setSpacing(0); horizontal->addWidget(rail);
    // The side bar runs the whole height of the window; the strip and the pages stand beside it.
    auto* column = new QVBoxLayout; column->setSpacing(0); column->addWidget(m_strip); column->addWidget(m_pages, 1); horizontal->addLayout(column, 1);
    m_library->setGridView(m_config.clipsView != QLatin1String("list")); m_shots->setGridView(m_config.screenshotsView != QLatin1String("list"));
    connect(m_library, &LibraryPage::filterChosen, this, [this](int filter, const QString& game) { m_libraryFilter = filter; m_libraryGame = game; updateNav(); });
    connect(m_shots, &LibraryPage::filterChosen, this, [this](int filter, const QString& game) { m_shotFilter = filter; m_shotGame = game; updateNav(); });
    // Chosen in the page, kept at once, as the weight of the export is.
    const auto keepViews = [this] {
        m_config.clipsView = m_saved.clipsView = m_library->gridView() ? QStringLiteral("grid") : QStringLiteral("list"); m_config.screenshotsView = m_saved.screenshotsView = m_shots->gridView() ? QStringLiteral("grid") : QStringLiteral("list");
        QString error; if (m_loadError.isEmpty() && !m_store.save(m_saved, error)) m_toasts->show(ToastHost::Warn, QStringLiteral("Choix non enregistré"), error);
    };
    connect(m_library, &LibraryPage::viewChosen, this, keepViews); connect(m_shots, &LibraryPage::viewChosen, this, keepViews);
    vertical->addLayout(horizontal, 1);
    m_toasts = new ToastHost(m_pages);
    // The window opens tall enough for the usual layout of the editor, as far as the screen allows, in the middle of it.
    if (const auto* place = QGuiApplication::primaryScreen()) {
        const QRect room = place->availableGeometry(); constexpr int titleBar = 40;
        resize(std::min(width(), room.width()), std::clamp(m_strip->height() + m_editor->roomyHeight(), minimumHeight(), std::max(minimumHeight(), room.height() - titleBar)));
        move(room.x() + (room.width() - width()) / 2, room.y() + std::max(0, (room.height() - height() - titleBar) / 2));
    }

    connectReplay();
    connectLibrary();
    connectScreenshots();
    connectCompressor();
    connectSettings();
    connectUpdates();
    connectEditor();
    connectOnboarding();
    connectFileTasks();
    watchLibraryFolder();
    connect(m_autoWatch, &QTimer::timeout, this, [this] { autoReplayTick(); });

    m_settings->refreshCatalog();
#ifdef Q_OS_WIN
    // Screens were once named by their device, which Windows may give to another screen after a sleep:
    // each profile now names its screen itself, written as such at once.
    bool stable = false;
    for (auto* config : {&m_config, &m_saved}) for (auto& kept : config->profiles) {
        const auto target = stableMonitorTarget(kept.video.targetId); if (target == kept.video.targetId) continue;
        kept.video.targetId = target; stable = true;
        for (const auto& candidate : m_settings->catalog().videoTargets) if (candidate.id == target) kept.video.targetLabel = candidate.label;
    }
    if (stable && m_loadError.isEmpty()) { QString error; if (m_store.save(m_saved, error)) qInfo("Écrans : profils mis à jour vers l'identifiant stable des écrans."); }
#endif
    m_settings->load(); m_settings->setSaved(m_saved); m_onboarding->setCatalog(m_settings->catalog()); spreadMix();
    // The first launch proposes the main screen; the user keeps it or chooses another, and the settings then hold that choice.
    if (m_firstLaunch) m_onboarding->proposeMainScreen();
    setPage(m_firstLaunch ? Onboarding : Library);
    if (!m_loadError.isEmpty()) m_toasts->show(ToastHost::Warn, QStringLiteral("Réglages illisibles"), QStringLiteral("Les réglages par défaut sont affichés. Le fichier d'origine sera conservé à côté du nouveau."));
    if (!labelsError.isEmpty()) m_toasts->show(ToastHost::Warn, QStringLiteral("Classement illisible"), labelsError);
    m_library->setLoading(true); m_shots->setLoading(true); refreshLibrary(); refreshOldCopies(); refreshScreenshots(); updateCapture();
}
void MainWindow::buildTray() {
    m_tray = new QSystemTrayIcon(windowIcon(), this); m_tray->setToolTip(appName());
    // A click brings the window back; the menu of the right button acts on the replay without it.
    connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) { if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) surface(); });
    connect(m_tray, &QSystemTrayIcon::messageClicked, this, [this] { surface(); });
    auto* trayMenu = new QMenu(this); trayMenu->setObjectName("tray-menu");
    connect(trayMenu->addAction(QStringLiteral("Ouvrir %1").arg(appName())), &QAction::triggered, this, [this] { surface(); });
    trayMenu->addSeparator();
    m_traySave = trayMenu->addAction(QStringLiteral("Sauvegarder le clip")); connect(m_traySave, &QAction::triggered, this, [this] { saveReplay(); });
    connect(trayMenu->addAction(QStringLiteral("Capturer une zone")), &QAction::triggered, this, [this] {
        QTimer::singleShot(180, this, &MainWindow::captureRegion);
    });
    connect(trayMenu->addAction(QStringLiteral("Prendre un screenshot")), &QAction::triggered, this, [this] { takeScreenshot(); });
    m_trayRecord = trayMenu->addAction(QString()); connect(m_trayRecord, &QAction::triggered, this, [this] { toggleRecording(); });
    m_trayToggle = trayMenu->addAction(QString()); connect(m_trayToggle, &QAction::triggered, this, [this] { toggleCapture(); });
    trayMenu->addSeparator();
    connect(trayMenu->addAction(QStringLiteral("Quitter %1").arg(appName())), &QAction::triggered, this, [this] { quit(); });
    m_tray->setContextMenu(trayMenu); refreshIcons(true);
}
void MainWindow::connectReplay() {
    connect(m_strip, &ReplayStrip::startRequested, this, [this] { startCapture(); });
    connect(m_strip, &ReplayStrip::stopRequested, this, [this] { stopCapture(); });
    connect(m_strip, &ReplayStrip::saveRequested, this, [this] { saveReplay(); });
    connect(m_strip, &ReplayStrip::recordRequested, this, [this] { toggleRecording(); });
    connect(m_recordHotkey, &GlobalHotkey::activated, this, [this] { toggleRecording(); });
    connect(m_markHotkey, &GlobalHotkey::activated, this, [this] { noteMark(); });
    // The game usually has the screen: a sound and the notification of the system say what happened.
    connect(m_replay, &ReplayEngine::recordingStarted, this, [this](const QString& path) {
        m_writingRecording = QDir::cleanPath(path);
        m_recordStartedAt = QDateTime::currentMSecsSinceEpoch(); m_recordStopAskedAt = 0;
        if (m_saved.recordSound) playClipSavedSound(m_saved.recordSoundId, m_saved.recordSoundVolume);
        const auto key = shortcutText(m_saved.recordHotkey);
        // Without a shortcut, the button of the bar stops it.
        const auto stop = key.isEmpty() ? QStringLiteral("Le bouton de la barre du haut l'arrête.") : QStringLiteral("%1 l'arrête.").arg(key);
        notifyCapture(QStringLiteral("Enregistrement démarré"), stop);
        m_toasts->show(ToastHost::Info, QStringLiteral("Enregistrement démarré"), QStringLiteral("%1 · %2").arg(QFileInfo(path).completeBaseName(), stop));
    });
    connect(m_replay, &ReplayEngine::recorded, this, [this](const QString& path, double seconds, bool kept, const QString& error) {
        m_writingRecording.clear();
        if (!kept) { m_toasts->show(ToastHost::Warn, QStringLiteral("Enregistrement non gardé"), error + QStringLiteral(".")); return; }
        // It ended when it was asked to; stopped by something else, it started about a second before it was asked.
        { const qint64 length = qRound64(seconds * 1000), end = m_recordStopAskedAt > m_recordStartedAt ? m_recordStopAskedAt : m_recordStartedAt - 1000 + length; keepMarks(path, end - length, end); }
        m_fresh.insert(path); refreshLibrary();
        if (m_saved.stopSound) playClipSavedSound(m_saved.stopSoundId, m_saved.stopSoundVolume);
        notifyCapture(QStringLiteral("Enregistrement sauvegardé"), QFileInfo(path).completeBaseName());
        const int total = qRound(seconds); const auto length = total >= 3600 ? QStringLiteral("%1 h %2 min").arg(total / 3600).arg(total / 60 % 60, 2, 10, QLatin1Char('0')) : total >= 60 ? QStringLiteral("%1 min %2 s").arg(total / 60).arg(total % 60, 2, 10, QLatin1Char('0')) : QStringLiteral("%1 s").arg(total);
        const auto detail = QStringLiteral("%1 · %2 · %3").arg(QFileInfo(path).completeBaseName(), length, formatBytes(QFileInfo(path).size()));
        const QList<ToastAction> actions{{QStringLiteral("Lire"), [this, path] { viewClips({path}, 0); }}, {QStringLiteral("Afficher dans le dossier"), [this, path] { revealFile(path); }}};
        if (error.isEmpty()) m_toasts->show(ToastHost::Ok, QStringLiteral("Enregistrement sauvegardé"), detail, actions);
        else m_toasts->show(ToastHost::Warn, QStringLiteral("Enregistrement arrêté : %1").arg(error.toLower()), detail + QStringLiteral(". Le fichier est gardé jusque-là."), actions);
    });
    connect(m_replay, &ReplayEngine::recordingFailed, this, [this](const QString& error) { m_toasts->show(ToastHost::Error, QStringLiteral("L'enregistrement n'a pas démarré"), error); });
    connect(m_replay, &ReplayEngine::replayFailed, this, [this](const QString& error) {
        m_toasts->show(ToastHost::Error, QStringLiteral("Replay indisponible"), error, {{QStringLiteral("Voir les réglages"), [this] { m_settings->showTab(0); setPage(Settings); }}}); updateCapture();
    });
    connect(m_strip, &ReplayStrip::fullScreenRequested, this, [this] { captureWholeScreen(); });
    connect(m_strip, &ReplayStrip::settingsRequested, this, [this] { m_settings->showTab(0); setPage(Settings); });
    connect(m_globalHotkey, &GlobalHotkey::activated, this, [this] { saveReplay(); });
    connect(m_replay, &ReplayEngine::changed, this, [this] { updateCapture(); });
    connect(m_replay, &ReplayEngine::failed, this, [this](const QString& error) {
        // A capture that stops stays written in the strip until the user acts; a failed save is a notification.
        if (m_replay->state() == ReplayEngine::State::Error) { m_replayError = firstLine(error); m_restartPending = false; m_auto.failed(); updateCapture(); }
        else m_toasts->show(ToastHost::Error, QStringLiteral("Le clip n'a pas pu être sauvegardé"), error);
    });
    connect(m_replay, &ReplayEngine::saved, this, [this](const QString& path, double seconds) {
        keepMarks(path, m_saveAskedAt - qRound64(seconds * 1000), m_saveAskedAt);
        m_strip->saved(); m_fresh.insert(path); savedFeedback(path); refreshLibrary();
        m_toasts->show(ToastHost::Ok, QStringLiteral("Clip sauvegardé"), QStringLiteral("%1 · %2 s · %3").arg(QFileInfo(path).completeBaseName()).arg(qRound(seconds)).arg(formatBytes(QFileInfo(path).size())),
            {{QStringLiteral("Ouvrir dans l'éditeur"), [this, path] { openClip(path); }}, {QStringLiteral("Compresser pour Discord"), [this, path] { openCompressor({path}, CompressorDialog::Discord); }}});
    });
}
void MainWindow::connectLibrary() {
    auto* review=m_library->review();
    review->mix=[this](const QString& file){return mixForClip(file);};
    connect(review,&ReviewPane::bookmarksRequested,this,[this,review] {
        const auto file=review->path();
        if(file.isEmpty())return;
        openClip(file);
        if(m_pages->currentWidget()==m_editor && m_editor->clipPath()==file)
            m_editor->findChild<Segmented*>("editor-tabs")->setCurrentIndex(4);
    });
    for(auto* page:{m_library,m_shots}) {
        connect(page,&LibraryPage::notice,this,[this](QString title,QString detail){m_toasts->show(ToastHost::Info,title,detail);});
        page->isProtected=[this](const QString& path){return m_protected.contains(path);};
        connect(page,&LibraryPage::undoTrashRequested,this,[this] {
            if(m_pendingTrash)m_pendingTrash->close();
        });
        connect(page,&LibraryPage::protectionRequested,this,[this,page](const QStringList& paths){
            if(paths.isEmpty()||filesBusy()||m_compress->busy())return;
            const auto before=m_protected;
            const bool lock=!std::all_of(paths.begin(),paths.end(),page->isProtected);
            for(const auto& path:paths){if(lock)m_protected.insert(path);else m_protected.remove(path);}
            if(!saveMarks()){
                m_protected=before;
                m_toasts->show(ToastHost::Error,"Protection non enregistrée","Vérifiez le dossier de réglages.");
                return;
            }
            page->updateProtection();
            m_toasts->show(ToastHost::Info,lock?"Protection activée":"Protection retirée",
                lock?QStringLiteral("Clipsapp conservera les originaux de cette sélection."):QString(),{},"lock");
        });
    }
    review->marks=[this](const QString& file){return m_marks.value(file);};
    review->volume=[this]{return m_saved.playbackVolume;};
    connect(review,&ReviewPane::shareRequested,this,[this,review](const QString& path){
        if(review->ready() && review->path()==path) openCompressor({path},CompressorDialog::Discord,false,false,true);
    });
    connect(m_shots,&LibraryPage::captureRequested,this,[this](bool region){
        if(region) captureRegion(); else takeScreenshot();
    });
    connect(m_library, &LibraryPage::openRequested, this, &MainWindow::openClip);
    connect(m_library, &LibraryPage::viewRequested, this, [this](const QStringList& playlist, int index) { viewClips(playlist, index); });
    connect(m_editor, &ClipEditor::fullScreenRequested, this, [this] { viewClips({m_editor->clipPath()}, 0, true); });
    connect(m_library, &LibraryPage::shareRequested, this, [this](const QStringList& paths) { openCompressor(paths, CompressorDialog::Discord); });
    connect(m_library, &LibraryPage::compressRequested, this, [this](const QStringList& paths) { openCompressor(paths, CompressorDialog::Choose); });
    connect(m_library, &LibraryPage::trashRequested, this, [this](const QStringList& paths) { deleteClips(paths); });
    connect(m_library, &LibraryPage::classifyRequested, this, &MainWindow::classifyClips);
    connect(m_library, &LibraryPage::renameRequested, this, &MainWindow::renameClip);
    connect(m_library, &LibraryPage::copyRequested, this, &MainWindow::copyFiles);
    connect(m_library, &LibraryPage::revealRequested, this, &MainWindow::revealFile);
    connect(m_library, &LibraryPage::startReplayRequested, this, [this] { startCapture(); });
    connect(m_library, &LibraryPage::chooseFolderRequested, this, [this] { chooseLibraryFolder(); });
    connect(m_library, &LibraryPage::favoriteRequested, this, [this](const QStringList& paths, bool favorite) {
        QString error; if (!m_labels.setFavorites(paths, favorite, error)) m_toasts->show(ToastHost::Error, QStringLiteral("Favoris non enregistrés"), error);
        rebuildLibrary();
    });
    for (auto* list : {m_library->list(), m_shots->list()}) {
        connect(list, &ClipListView::fileDragStarted, this, [this, list](int count, int unavailable) {
            if (warnShared(list->selectedPaths())) return;
            m_toasts->show(ToastHost::Info, count > 1 ? QStringLiteral("Déposez les %1 fichiers dans Discord").arg(count) : QStringLiteral("Déposez le fichier dans Discord"),
                QStringLiteral("Dans un message privé ou un salon, puis validez l'envoi.") + (unavailable ? QStringLiteral(" %1 fichier(s) indisponible(s) écarté(s).").arg(unavailable) : QString()));
        });
        connect(list, &ClipListView::fileDragUnavailable, this, [this] { m_toasts->show(ToastHost::Warn, QStringLiteral("Fichiers introuvables"), QStringLiteral("La sélection n'existe plus sur le disque. La liste est actualisée.")); refreshLibrary(); refreshScreenshots(); });
    }
    connect(m_library, &LibraryPage::selectionBarVisible, this, [this](bool visible) { if (m_pages->currentWidget() == m_library) m_toasts->setBottomInset(visible ? 88 : 20); });
}
void MainWindow::connectScreenshots() {
    // Screenshots: the same list and the same marks as the clips, and an editor of their own.
    connect(m_shots, &LibraryPage::openRequested, this, &MainWindow::openScreenshot);
    connect(m_shots, &LibraryPage::viewRequested, this, &MainWindow::viewImages);
    connect(m_shots, &LibraryPage::trashRequested, this, [this](const QStringList& paths) { deleteClips(paths); });
    connect(m_shots, &LibraryPage::classifyRequested, this, &MainWindow::classifyClips);
    connect(m_shots, &LibraryPage::renameRequested, this, &MainWindow::renameClip);
    connect(m_shots, &LibraryPage::copyRequested, this, &MainWindow::copyFiles);
    connect(m_shots, &LibraryPage::revealRequested, this, &MainWindow::revealFile);
    connect(m_shots, &LibraryPage::favoriteRequested, this, [this](const QStringList& paths, bool favorite) {
        QString error; if (!m_labels.setFavorites(paths, favorite, error)) m_toasts->show(ToastHost::Error, QStringLiteral("Favoris non enregistrés"), error);
        rebuildScreenshots();
    });
    connect(m_shots, &LibraryPage::selectionBarVisible, this, [this](bool visible) { if (m_pages->currentWidget() == m_shots) m_toasts->setBottomInset(visible ? 88 : 20); });
    connect(m_shotEditor, &ScreenshotEditor::backRequested, this, [this] { setPage(Screenshots); });
    connect(m_shotEditor, &ScreenshotEditor::renameRequested, this, &MainWindow::renameClip);
    connect(m_shotEditor, &ScreenshotEditor::deleteRequested, this, [this](const QString& path, bool confirmed) { deleteClips({path}, confirmed); });
    connect(m_shotEditor, &ScreenshotEditor::copyRequested, this, &MainWindow::copyFiles);
    connect(m_shotEditor, &ScreenshotEditor::revealRequested, this, &MainWindow::revealFile);
    connect(m_shotEditor, &ScreenshotEditor::openRequested, this, &MainWindow::openScreenshot);
    connect(m_shotEditor, &ScreenshotEditor::failed, this, [this](const QString& title, const QString& detail) { m_toasts->show(ToastHost::Error, title, detail); });
    connect(m_shotEditor, &ScreenshotEditor::saved, this, [this](const QString& path, const QString& original) {
        // A cropped picture keeps the game of the one it comes from.
        const auto game = m_labels.gameFor(original, {}); QString error; if (!game.isEmpty()) m_labels.setGame(path, game, error);
        m_freshShots.insert(path); refreshScreenshots();
    });
    connect(m_editor, &ClipEditor::screenshotRequested, this, &MainWindow::screenshotFromClip);
    connect(m_editor, &ClipEditor::revealRequested, this, &MainWindow::revealFile);
    connect(m_editor, &ClipEditor::marksChanged, this, [this](const QString& path, const QList<qint64>& marks) { if (marks.isEmpty()){m_marks.remove(path);m_markLabels.remove(path);}else{m_marks.insert(path,marks);m_markLabels[path]=m_editor->markLabels();} saveMarks(); });
    // The edits not yet exported and the bookmarks of the clips are kept beside the settings.
    setDenoiseFolder(QDir(m_configDirectory).filePath(QStringLiteral("cache/denoise"))); m_editor->setDraftsFile(QDir(m_configDirectory).filePath(QStringLiteral("editor-drafts.json"))); loadMarks();
    connect(m_settings->gamepad(), &Gamepad::screenshotRequested, this, [this] {
        if (m_shortcutsArmed) takeScreenshot(true);
    });
    connect(m_settings->gamepad(), &Gamepad::saveRequested, this, [this] {
        if (m_shortcutsArmed && m_replay->replaying() && !m_replay->exporting()) saveReplay();
    });
    connect(m_regionHotkey, &GlobalHotkey::activated, this, [this] {
        for (auto* focus=QApplication::focusWidget(); focus; focus=focus->parentWidget())
            if (qobject_cast<QKeySequenceEdit*>(focus)) return;
        captureRegion();
    }, Qt::QueuedConnection);
    connect(m_settings, &SettingsPage::retryRegion, this, &MainWindow::bindRegionHotkey);
    connect(m_shotHotkey, &GlobalHotkey::activated, this, [this] { takeScreenshot(); });
    connect(m_shotTask, &QFutureWatcher<QString>::finished, this, [this] { screenshotDone(); });
    connect(m_imageScan, &QFutureWatcher<LibraryScan>::finished, this, [this] {
        auto result = m_imageScan->result();
        if (m_imageRescanPending) { m_imageRescanPending = false; refreshScreenshots(); return; }
        for (auto& image : result.clips) image.game = m_labels.gameFor(image.path, image.game);
        const auto same = [](const ClipEntry& left, const ClipEntry& right) { return left.path == right.path && left.size == right.size && left.modified == right.modified && left.game == right.game; };
        const bool unchanged = m_imagesScanned && result.clips.size() == m_images.size() && std::equal(result.clips.cbegin(), result.clips.cend(), m_images.cbegin(), same);
        m_images = result.clips; m_imagesScanned = true; m_shots->setLoading(false);
        if (!unchanged || !m_selectShotsAfterScan.isEmpty()) rebuildScreenshots();
        if (!m_selectShotsAfterScan.isEmpty()) {
            if (m_selectShotsAfterScan.size()==1 && m_freshShots.contains(m_selectShotsAfterScan.first()))
                m_shots->revealFile(m_selectShotsAfterScan.first());
            else m_shots->select(m_selectShotsAfterScan);
            m_selectShotsAfterScan.clear();
        }
        fileClassifiedClips();
    });
}
void MainWindow::connectCompressor() {
    connect(m_compressor, &CompressorPage::compressRequested, this, [this](const QStringList& paths, int goal) { openCompressor(paths, goal == CompressorPage::Discord ? CompressorDialog::Discord : CompressorDialog::Space); });
    connect(m_compressor, &CompressorPage::libraryRequested, this, [this] { QStringList paths; for (const auto& clip : m_clips) paths.append(clip.path); openCompressor(paths, CompressorDialog::Space, false, true); });
    connect(m_compressor, &CompressorPage::batchRequested, this, [this] { openCompressor({}, CompressorDialog::Space); });
    connect(m_compressor, &CompressorPage::openOldCopiesRequested, this, [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(QDir(m_saved.libraryPath).filePath("Partage Discord"))); });
    connect(m_compressor, &CompressorPage::deleteOldCopiesRequested, this, [this] { deleteClips(m_oldCopies); });
    connect(m_compressor, &CompressorPage::selectionBarVisible, this, [this](bool visible) { if (m_pages->currentWidget() == m_compressor) m_toasts->setBottomInset(visible ? 88 : 20); });
    connect(m_compressor, &CompressorPage::limitChosen, this, [this](qint64 bytes) {
        m_config.discordLimitBytes = m_saved.discordLimitBytes = bytes; QString error; if (!m_store.save(m_saved, error)) m_toasts->show(ToastHost::Error, QStringLiteral("Limite non enregistrée"), error);
        m_settings->setSaved(m_saved); rebuildLibrary();
    });
    connect(m_batch, &DiscordBatch::runningChanged, this, [this] { updateBusy(); updateNav(); });
    connect(m_batch, &DiscordBatch::changed, this, [this] { updateNav(); });
    connect(m_compress, &CompressBatch::runningChanged, this, [this] { updateBusy(); updateNav(); });
    connect(m_compress, &CompressBatch::changed, this, [this] {
        updateNav();
        // The previews stop reading while an original is replaced, and start again once it is done.
        if (m_cacheHeldForCompress && !m_compress->replacing()) { m_cacheHeldForCompress = false; if (!filesBusy()) m_cache->setActive(true); }
    });
    // Whatever reads an original lets go of it before it is replaced; the editor opens again on the new file.
    m_compress->setRelease([this](const QString& path) {
        if (m_editor->clipPath() == path) { m_reopenAfterCompress = m_pages->currentWidget() == m_editor ? path : QString(); m_editor->suspend(); }
        if (m_viewer && m_viewer->currentPath() == path) m_viewer->finish();
        m_cacheHeldForCompress = true; m_library->releasePreview(); m_cache->setActive(false);
    });
    connect(m_compress, &CompressBatch::replaced, this, [this](const QString& path, const QString& original) {
        QString error; if (QFileInfo(path).absoluteFilePath().compare(QFileInfo(original).absoluteFilePath(), Qt::CaseInsensitive) != 0) { m_labels.moveClip(original, path, error); m_editor->moveClip(original, path); if (m_marks.contains(original)) { m_marks.insert(path, m_marks.take(original)); if(m_markLabels.contains(original))m_markLabels.insert(path,m_markLabels.take(original)); saveMarks(); } }
        refreshLibrary();
        if (std::exchange(m_reopenAfterCompress, QString()) == original && m_pages->currentWidget() == m_editor) openClip(path);
    });
    // One clip, compared before it was replaced: the comparison said it all, a notification is enough.
    connect(m_compress, &CompressBatch::replaced, this, [this](const QString& path, const QString& original) {
        if (!m_compress->options().review) return;
        for (const auto& job : m_compress->jobs()) if (job.source == original && job.state == CompressJob::Replaced) {
            const auto gained = job.before > 0 ? qRound(100.0 * (job.before - job.after) / job.before) : 0;
            m_toasts->show(ToastHost::Ok, QStringLiteral("%1 gagnés").arg(formatBytes(job.before - job.after)),
                QStringLiteral("%1 · %2 → %3 (−%4 %), original %5.").arg(QFileInfo(path).completeBaseName(), formatBytes(job.before), formatBytes(job.after)).arg(gained).arg(job.permanent ? QStringLiteral("supprimé définitivement") : QStringLiteral("à la corbeille"))
                    + (job.note.isEmpty() ? QString() : QStringLiteral(" ") + job.note),
                {{QStringLiteral("Lire"), [this, path] { viewClips({path}, 0); }}}, QStringLiteral("compress"));
        }
    });
    connect(m_compress, &CompressBatch::finished, this, [this](int replaced, int failed, bool cancelled) {
        updateBusy(); refreshLibrary();
        // A library that compressed in the background says what it gave; the dialog says it itself.
        if (m_compressDialog || m_compress->options().review) return;
        // The room gained comes first; the details keep what this compression did, whatever comes after it.
        const auto saved = m_compress->savedBytes(); const auto jobs = m_compress->jobs(); const bool permanent = m_compress->options().permanent;
        const auto title = saved > 0 ? QStringLiteral("%1 gagnés").arg(formatBytes(saved)) : cancelled ? QStringLiteral("Compression arrêtée") : QStringLiteral("Compression terminée, aucune place gagnée");
        QString text = replaced ? QStringLiteral("%1 clip%2 compressé%2 sur %3, %4.").arg(replaced).arg(replaced > 1 ? "s" : "").arg(jobs.size()).arg(permanent ? QStringLiteral("originaux supprimés") : QStringLiteral("originaux à la corbeille")) : QStringLiteral("Les originaux sont gardés tels quels.");
        if (failed) text += QStringLiteral(" %1 échec%2.").arg(failed).arg(failed > 1 ? "s" : "");
        if (cancelled && saved > 0) text += QStringLiteral(" Compression arrêtée avant la fin.");
        m_toasts->show(failed ? ToastHost::Warn : ToastHost::Ok, title, text, {{QStringLiteral("Détails"), [this, jobs, permanent] { showCompressionReport(this, jobs, permanent); }}}, QStringLiteral("compress"), true);
    });
    connect(m_batch, &DiscordBatch::highQualityReady, this, [this](const QString& path, const QString& original, const ClipEdit& edit) {
        const auto game = m_labels.gameFor(original, {}); QString error; if (!game.isEmpty()) m_labels.setGame(path, game, error);
        m_editor->noteHighQualityExport(original, edit); refreshLibrary();
        if (m_editor->clipPath() == original && !m_editor->clipInfo().mixed) learnMix(editLevels(edit), gameOf(original));
    });
}
void MainWindow::connectSettings() {
    connect(m_settings, &SettingsPage::edited, this, [this] { setWindowModified(dirty()); updateCapture(); });
    connect(m_settings, &SettingsPage::saveRequested, this, [this] { saveConfig(); });
    connect(m_settings, &SettingsPage::revertRequested, this, [this] { revertConfig(); });
    // The settings wait for the whole capture: the replay and a recording stop together.
    connect(m_settings, &SettingsPage::themePreviewed, this, [this] { refreshIcons(false); });
    connect(m_settings, &SettingsPage::stopReplayRequested, this, [this] { m_restartPending = false; m_auto.stoppedByUser(); m_replay->stop(); });
    connect(m_settings,&SettingsPage::journalRequested,this,&MainWindow::showChangelog);
    connect(m_settings,&SettingsPage::storageRequested,this,[this]{setPage(Compressor);});
    connect(m_settings, &SettingsPage::copyDiagnosticRequested, this, [this] { copyDiagnostic(); });
    if (auto* history = m_replay->history()) {
        connect(m_settings, &SettingsPage::exportHistoryRequested, history, [history] {
            history->exportTo(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
        });
        connect(history, &History::writeFailed, this, [this] {
            m_toasts->show(ToastHost::Warn, QStringLiteral("Historique de performance incomplet"),
                QStringLiteral("Impossible d’écrire les mesures. Vérifiez l’espace disponible dans le dossier des réglages."));
        });
        connect(history, &History::exported, this, [this](const QString& path, const QString& error) {
            if (path.isEmpty()) { m_toasts->show(ToastHost::Error, QStringLiteral("Export impossible"), error); return; }
            m_toasts->show(error.isEmpty() ? ToastHost::Ok : ToastHost::Warn, QStringLiteral("Historique exporté dans Téléchargements"),
                QFileInfo(path).fileName() + (error.isEmpty() ? QString() : " · " + error),
                {{QStringLiteral("Ouvrir le dossier"), [path] { QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath())); }}});
        });
    }
    connect(m_settings, &SettingsPage::chooseFolderRequested, this, [this] { chooseLibraryFolder(); });
    connect(m_settings, &SettingsPage::openSettingsFolderRequested, this, [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(m_store.filePath()).absolutePath())); });
    connect(m_settings, &SettingsPage::notice, this, [this](const QString& title, const QString& text) { m_toasts->show(ToastHost::Ok, title, text); });
}
void MainWindow::connectUpdates() {
    connect(m_settings, &SettingsPage::checkUpdatesRequested, this, [this] { m_updates->check(true); });
    connect(m_updates, &UpdateService::changed, this, [this] { refreshUpdateButton(); });
    connect(m_updates, &UpdateService::available, this, [this](bool manual) {
        if (manual) { showUpdate(); return; }
        m_toasts->show(ToastHost::Info, QStringLiteral("Clipsapp %1 est disponible").arg(m_updates->info().version.toString()), QStringLiteral("Vous utilisez la version %1.").arg(m_updates->currentVersion()),
            {{QStringLiteral("Voir la mise à jour"), [this] { showUpdate(); }}}, QStringLiteral("save"));
    });
    connect(m_updates, &UpdateService::upToDate, this, [this](bool manual) { if (manual) m_toasts->show(ToastHost::Ok, QStringLiteral("Clipsapp est à jour"), QStringLiteral("La version %1 est la dernière publiée.").arg(m_updates->currentVersion())); });
    connect(m_updates, &UpdateService::checkFailed, this, [this](const QString& error, bool manual) { if (manual) m_toasts->show(ToastHost::Warn, QStringLiteral("Vérification impossible"), error); });
    // The application often stays open for days beside the games: it looks again four times a day.
    auto* again = new QTimer(this); again->setInterval(6 * 60 * 60 * 1000); again->start();
    connect(again, &QTimer::timeout, this, [this] { if (m_saved.checkUpdates) m_updates->check(); });
}
void MainWindow::connectEditor() {
    connect(m_editor, &ClipEditor::backRequested, this, [this] { setPage(Library); });
    connect(m_editor,&ClipEditor::directDiscord,this,[this]{
        if(m_editor->ready()){m_editor->pausePlayback(); openCompressor({m_editor->clipPath()},CompressorDialog::Discord,true);}
    });
    connect(m_editor, &ClipEditor::discordRequested, this, [this](const ClipInfo&, const ClipEdit&) { openCompressor({m_editor->clipPath()}, CompressorDialog::Choose, true); });
    connect(m_editor, &ClipEditor::exported, this, [this](const QString& path, const QString& original) {
        const auto game = m_labels.gameFor(original, {}); QString error;
        if (!game.isEmpty() && !m_labels.setGame(path, game, error)) m_toasts->show(ToastHost::Warn, QStringLiteral("Classement non repris"), error);
        m_fresh.insert(path); refreshLibrary();
        if (m_editor->clipPath() == original && !m_editor->clipInfo().mixed) learnMix(editLevels(m_editor->exportedEdit()), gameOf(original));
    });
    // Chosen in the editor, kept at once: the settings page has nothing to say about it.
    connect(m_editor, &ClipEditor::lightenChosen, this, [this](bool on) {
        if (on == m_saved.editorLighten) return;
        m_config.editorLighten = m_saved.editorLighten = on;
        QString error; if (m_loadError.isEmpty() && !m_store.save(m_saved, error)) m_toasts->show(ToastHost::Warn, QStringLiteral("Choix non enregistré"), error);
    });
    connect(m_editor, &ClipEditor::mixChosen, this, [this](const TrackMix& mix) {
        // Kept for the game of the clip: the clips of other games keep theirs.
        if (const auto game = gameOf(m_editor->clipPath()); !game.isEmpty()) {
            adoptGameMix(game, mix); m_toasts->show(ToastHost::Ok, QStringLiteral("Volumes de %1 enregistrés").arg(game), QStringLiteral("Les clips %1 s'ouvrent avec ces volumes ; ceux des autres jeux ne changent pas. Ils se retrouvent dans Réglages › Audio.").arg(game));
            return;
        }
        adoptMix(mix); m_toasts->show(ToastHost::Ok, QStringLiteral("Volumes habituels enregistrés"), QStringLiteral("Les prochains clips s'ouvrent avec ces volumes. Ils se règlent aussi dans Réglages › Audio."));
    });
    connect(m_editor, &ClipEditor::deleteRequested, this, [this](const QString& path, bool confirmed) { deleteClips({path}, confirmed); });
    connect(m_editor, &ClipEditor::renameRequested, this, &MainWindow::renameClip);
    connect(m_editor, &ClipEditor::openRequested, this, &MainWindow::openClip);
    connect(m_editor, &ClipEditor::failed, this, [this](const QString& title, const QString& detail) { m_toasts->show(ToastHost::Error, title, detail); });
}
void MainWindow::connectOnboarding() {
    // The welcome page writes its choices straight into the configuration; the settings form follows before it is read again.
    connect(m_onboarding, &OnboardingPage::chooseFolderRequested, this, [this] { m_settings->load(); chooseLibraryFolder(); m_onboarding->refresh(); });
    connect(m_onboarding, &OnboardingPage::finished, this, [this](bool start) {
        m_config.startMenuShortcut = m_onboarding->startMenuWanted();
        m_firstLaunch = false; m_settings->load(); saveConfig(false); setPage(Library);
        if (start) startCapture();
    });
}
void MainWindow::connectFileTasks() {
    connect(m_trash, &QFutureWatcher<ClipTrashResult>::finished, this, [this] {
        const auto result = m_trash->result(); QString error;
        if (!result.removed.isEmpty()) {
            m_labels.forget(result.removed, error);
            { bool marked = false; for (const auto& path : result.removed){marked |= m_marks.remove(path)>0;m_markLabels.remove(path);} if (marked) saveMarks(); }
            for (const auto& path : result.removed) { m_editor->forgetClip(path); m_fresh.remove(path); m_freshShots.remove(path); m_shotEditor->forgetImage(path); }
            // The screenshot shown is gone: back to the list.
            if (m_pages->currentWidget() == m_shotEditor && m_shotEditor->imagePath().isEmpty()) setPage(Screenshots);
        }
        m_cache->setActive(true); updateBusy(); refreshLibrary(); refreshOldCopies(); refreshScreenshots();
        const auto count = result.removed.size();
        if (!result.errors.isEmpty()) m_toasts->show(ToastHost::Warn, QStringLiteral("%1 fichier(s) sont restés en place").arg(result.errors.size()), result.errors.first());
        else if (count && m_trashPermanent) m_toasts->show(ToastHost::Ok, count > 1 ? QStringLiteral("%1 fichiers supprimés définitivement").arg(count) : QStringLiteral("Fichier supprimé définitivement"), QStringLiteral("Ils ne sont pas dans la corbeille du système."));
        else if (count) m_toasts->show(ToastHost::Ok, count > 1 ? QStringLiteral("%1 fichiers mis à la corbeille").arg(count) : QStringLiteral("Fichier mis à la corbeille"), QStringLiteral("La corbeille du système permet de les récupérer."));
        if (!error.isEmpty()) m_toasts->show(ToastHost::Warn, QStringLiteral("Classement non mis à jour"), error);
    });
    connect(m_rename, &QFutureWatcher<ClipRename>::finished, this, [this] {
        const auto result = m_rename->result(); const auto from = m_renaming; m_renaming.clear(); m_cache->setActive(true); updateBusy();
        const auto reopen = m_reopenAfterRename; m_reopenAfterRename.clear();
        if (!result.error.isEmpty()) { m_toasts->show(ToastHost::Error, isImageFile(from) ? QStringLiteral("Le screenshot n'a pas été renommé") : QStringLiteral("Le clip n'a pas été renommé"), result.error); if (!reopen.isEmpty()) openClip(from); return; }
        if(m_protected.remove(from)){m_protected.insert(result.path);saveMarks();}
        if (m_marks.contains(from)) { m_marks.insert(result.path, m_marks.take(from)); if(m_markLabels.contains(from))m_markLabels.insert(result.path,m_markLabels.take(from)); saveMarks(); }
        QString error; m_labels.moveClip(from, result.path, error); m_editor->moveClip(from, result.path); m_shotEditor->moveImage(from, result.path);
        if (m_fresh.remove(from)) m_fresh.insert(result.path);
        if (m_freshShots.remove(from)) m_freshShots.insert(result.path);
        m_selectAfterScan = {result.path}; refreshLibrary(); refreshOldCopies(); refreshScreenshots();
        if (!reopen.isEmpty()) openClip(result.path);
    });
    connect(m_move, &QFutureWatcher<FileMoves>::finished, this, [this] {
        const auto result = m_move->result(); m_cache->setActive(true); updateBusy();
        finishFiling(std::exchange(m_filing, {}), result, std::exchange(m_filingAutomatic, false));
    });
    connect(m_shareScan, &QFutureWatcher<LibraryScan>::finished, this, [this] {
        if (m_shareRescanPending) { m_shareRescanPending = false; refreshOldCopies(); return; }
        m_oldCopies.clear(); m_oldCopyBytes = 0; for (const auto& copy : m_shareScan->result().clips) { m_oldCopies.append(copy.path); m_oldCopyBytes += copy.size; }
        m_compressor->setOldCopies(int(m_oldCopies.size()), m_oldCopyBytes);
    });
    connect(m_scan, &QFutureWatcher<LibraryScan>::finished, this, [this] {
        auto result = m_scan->result();
        if (!m_writingRecording.isEmpty()) result.clips.removeIf([this](const auto& clip) {
            return clip.path.compare(m_writingRecording, Qt::CaseInsensitive) == 0;
        });
        if (m_rescanPending) { m_rescanPending = false; refreshLibrary(); return; }
        for (auto& clip : result.clips) clip.game = m_labels.gameFor(clip.path, clip.game);
        // The folder is read again on every change seen in it: a list that is still the same is left as it is.
        const auto same = [](const ClipEntry& left, const ClipEntry& right) { return left.path == right.path && left.size == right.size && left.modified == right.modified && left.game == right.game && left.name == right.name; };
        const bool unchanged = m_scanned && result.clips.size() == m_clips.size() && std::equal(result.clips.cbegin(), result.clips.cend(), m_clips.cbegin(), same);
        m_clips = result.clips; m_scanned = true;
        m_library->setLoading(false); if (!unchanged || !m_selectAfterScan.isEmpty()) rebuildLibrary();
        if (!m_selectAfterScan.isEmpty()) { m_library->select(m_selectAfterScan); m_selectAfterScan.clear(); }
        if (!result.warning.isEmpty() && result.warning != m_scanWarning) m_toasts->show(ToastHost::Warn, QStringLiteral("Bibliothèque volumineuse"), result.warning);
        m_scanWarning = result.warning; fileClassifiedClips();
    });
    auto* find = new QShortcut(QKeySequence::Find, this);
    connect(find, &QShortcut::activated, this, [this] {
        auto* page=m_pages->currentWidget();
        if(page==m_editor || page==m_shotEditor || page==m_onboarding)return;
        if(page==m_shots){m_shots->focusSearch();return;}
        if(page!=m_library)setPage(Library);
        m_library->focusSearch();
    });
    connect(m_library->searchBox()->findChild<QLineEdit*>(),&QLineEdit::textEdited,this,[this] {
        if(m_pages->currentWidget()==m_settings||m_pages->currentWidget()==m_compressor||m_pages->currentWidget()==m_journal)setPage(Library);
    });
}
void MainWindow::watchLibraryFolder() {
    // A clip copied, renamed or deleted from the Explorer shows in the lists by itself. What changes
    // comes in bursts, a copy most of all: the lists are read again once it settles.
    connect(m_folderWatch, &FolderWatcher::changed, this, [this](const QStringList& paths) {
        bool library = paths.isEmpty(), sharing = paths.isEmpty(), shots = paths.isEmpty();
        for (const auto& path : paths) {
            // A file that is neither a clip nor a picture, written under a temporary name for instance,
            // changes nothing in the lists. A folder, or what is already gone, may have held some.
            const QFileInfo file(QDir(m_saved.libraryPath).filePath(path)); const auto first = path.section('/', 0, 0);
            if (!m_writingRecording.isEmpty() && file.absoluteFilePath().compare(m_writingRecording, Qt::CaseInsensitive) == 0) continue;
            if (file.isFile() && !QStringList{"mp4", "mkv", "webm", "mov", "avi"}.contains(file.suffix().toLower()) && !isImageFile(path)) continue;
            if (first.compare(QStringLiteral("Partage Discord"), Qt::CaseInsensitive) == 0) sharing = true;
            else if (first.compare(QStringLiteral("Screenshots"), Qt::CaseInsensitive) == 0) shots = true;
            else library = true;
        }
        m_folderLibrary |= library; m_folderSharing |= sharing; m_folderShots |= shots;
        if (library || sharing || shots) m_folderSettle->start();
    });
    connect(m_folderSettle, &QTimer::timeout, this, [this] {
        if (std::exchange(m_folderLibrary, false)) refreshLibrary();
        if (std::exchange(m_folderSharing, false)) refreshOldCopies();
        if (std::exchange(m_folderShots, false)) refreshScreenshots();
    });
}
QWidget* MainWindow::buildRail() {
    // A narrow bar of four pages, the logo above them; the games are filters at the top of each library.
    auto* rail = new QFrame; m_rail = rail; rail->setObjectName("sidebar"); rail->setFixedWidth(86);
    auto* layout = new QVBoxLayout(rail); layout->setContentsMargins(6, 14, 5, 12); layout->setSpacing(0); layout->addWidget(new RailLogo); layout->addSpacing(32);
    auto* clips = new NavButton(QStringLiteral("clips"), QStringLiteral("Clips")); clips->setObjectName("nav-clips"); m_clipsNav = clips; layout->addWidget(clips); layout->addSpacing(19);
    auto* shots = new NavButton(QStringLiteral("image"), QStringLiteral("Captures")); shots->setObjectName("nav-screenshots"); m_shotsNav = shots; layout->addWidget(shots); layout->addSpacing(19);
    auto* share = new NavButton(QStringLiteral("compress"), QStringLiteral("Compresser")); share->setObjectName("nav-compressor"); m_compressNav = share; layout->addWidget(share);
    auto* settings = new NavButton(QStringLiteral("settings"), QStringLiteral("Réglages")); settings->setObjectName("nav-settings"); m_settingsNav = settings;
    layout->addStretch(1);

    // A newer version waits here, out of the way, until the user wants it.
    m_updateButton = new Button(QStringLiteral("save"), QString(), Button::Primary, Button::Small); m_updateButton->setObjectName("update-available"); m_updateButton->hide(); layout->addWidget(m_updateButton); layout->addSpacing(8);
    // The settings sit at the foot of the bar, apart from the three pages of clips, just above the version.
    layout->addWidget(settings); layout->addSpacing(19);layout->addWidget(separator());layout->addSpacing(8);
    connect(m_updateButton, &QPushButton::clicked, this, [this] { showUpdate(); });
    auto* foot = new QVBoxLayout; foot->setContentsMargins(0, 0, 0, 0); foot->setSpacing(6);
    // The version opens the journal of the versions, on the one in use.
    auto* version = new QPushButton(QStringLiteral(CLIPSAPP_VERSION)); version->setObjectName("app-version"); version->setFont(uiFont(11)); version->setCursor(Qt::PointingHandCursor); version->setFocusPolicy(Qt::TabFocus);
    m_versionButton=version;version->setCheckable(true);
    version->setToolTip(QStringLiteral("Voir les nouveautés de chaque version")); version->setFlat(true);
    setThemedStyleSheet(version, QStringLiteral("QPushButton#app-version { border: none; background: transparent; padding: 0; text-align: center; color: {text2}; } QPushButton#app-version:hover, QPushButton#app-version:checked { color: {accent};background:{accentSoft};border-radius:16px; }"));
    version->setText(QStringLiteral("v")+version->text()+"\nJournal");version->setFixedSize(74,60);version->setFont(uiFont(13,QFont::DemiBold));
    foot->addWidget(version, 0, Qt::AlignHCenter); layout->addLayout(foot);
    for (auto* button : {clips, shots, share, settings}) layout->setAlignment(button, Qt::AlignHCenter);
    connect(version, &QPushButton::clicked, this, [this] { showChangelog(); });
    // A page keeps the filter chosen in it: coming back to it does not undo the choice.
    connect(clips, &QPushButton::clicked, this, [this] { setPage(Library); });
    connect(shots, &QPushButton::clicked, this, [this] { setPage(Screenshots); });
    connect(share, &QPushButton::clicked, this, [this] { setPage(Compressor); refreshOldCopies(); });
    connect(settings, &QPushButton::clicked, this, [this] { setPage(Settings); });
    return rail;
}
void MainWindow::rebuildRail() {
    // The filters of one kind, offered at the top of the page they filter: every entry, the favourites, its games by number, and what has none.
    const auto fill = [this](const QList<ClipEntry>& entries, int& filter, QString& selected, LibraryPage* page) {
        QHash<QString, int> counts; int favorites = 0; for (const auto& entry : entries) { ++counts[entry.game]; if (m_labels.isFavorite(entry.path)) ++favorites; }
        QList<QPair<QString, int>> games; for (auto it = counts.cbegin(); it != counts.cend(); ++it) if (it.key() != unclassified) games.append({it.key(), it.value()});
        std::sort(games.begin(), games.end(), [](const auto& left, const auto& right) { return left.second != right.second ? left.second > right.second : left.first.localeAwareCompare(right.first) < 0; });
        // A filter whose last entry has gone falls back to every one.
        if (filter == LibraryPage::Game && !counts.contains(selected)) { filter = LibraryPage::All; selected.clear(); page->setFilter(LibraryPage::All); }
        QList<LibraryPage::Chip> chips;
        if (!entries.isEmpty()) { chips.append({QStringLiteral("Tous"), int(entries.size()), LibraryPage::All, {}}); chips.append({QStringLiteral("Favoris"), favorites, LibraryPage::Favorites, {}}); }
        for (const auto& game : games) chips.append({game.first, game.second, LibraryPage::Game, game.first});
        if (counts.contains(unclassified) && !games.isEmpty()) chips.append({QStringLiteral("Non classés"), counts.value(unclassified), LibraryPage::Game, unclassified});
        page->setChips(chips);
    };
    fill(m_clips, m_libraryFilter, m_libraryGame, m_library);
    fill(m_images, m_shotFilter, m_shotGame, m_shots);
    nav(m_clipsNav)->setNote(QString::number(m_clips.size())); nav(m_shotsNav)->setNote(QString::number(m_images.size())); updateNav();
}
void MainWindow::updateNav() {
    const auto* current = m_pages->currentWidget(); const bool library = current == m_library, shots = current == m_shots;
    // The filters are in the page: the side bar only says which page is shown.
    m_versionButton->setChecked(current==m_journal);
    nav(m_clipsNav)->setChecked(library || current==m_editor); nav(m_shotsNav)->setChecked(shots || current==m_shotEditor);
    nav(m_compressNav)->setChecked(current == m_compressor); nav(m_settingsNav)->setChecked(current == m_settings);
    // A library compressing in the background says how far it is, beside its entry.
    if (m_compress->running() && !m_compress->options().review) nav(m_compressNav)->setNote(QStringLiteral("%1 %").arg(m_compress->percent()), true);
    else if (m_batch->running()) nav(m_compressNav)->setNote(QStringLiteral("%1 %").arg(m_batch->percent()), true);
    else nav(m_compressNav)->setNote(QString());
}
void MainWindow::setPage(Page page) {
    auto* target = m_pages->widget(page);
    const auto old=m_pages->currentIndex();
    if(old!=page && m_pendingTrash)m_pendingTrash->close();
    if(old!=page && isVisible()){
        QWidget* choices[]={m_clipsNav,m_compressNav,m_settingsNav,m_clipsNav,nullptr,m_shotsNav,m_shotsNav,m_versionButton};
        if(old>=0)motion::glide(choices[old],choices[page]);
        if(old!=Editor&&old!=ScreenshotView)motion::reveal(m_pages);
    }
    if (page != Editor) m_editor->release();
    const bool editing = page==Editor || page==ScreenshotView;
    m_library->searchBox()->setEnabled(!editing && page!=Onboarding);
    m_shots->searchBox()->setEnabled(!editing && page!=Onboarding);
    m_rail->setVisible(!editing || width()>=1360); m_rail->setEnabled(page != Onboarding);
    m_pages->setCurrentWidget(target);
    m_strip->showSearch(page==Screenshots||page==ScreenshotView);
    if(page==Library&&old==Editor)m_library->updateFilters();
    if (page == Settings && m_settings->currentTab() == 1) m_settings->refreshSources();
    m_toasts->setBottomInset((page == Library && !m_library->selectedPaths().isEmpty()) || (page == Screenshots && !m_shots->selectedPaths().isEmpty()) || (page == Compressor && m_compressor->selectionShown()) ? 88 : 20);
    updateNav(); updateCapture();
}
RecordingProfile& MainWindow::profile() {
    if (auto* active = m_config.activeProfile()) return *active;
    return m_config.profiles.first();
}
bool MainWindow::dirty() const { return m_config.toJson() != m_saved.toJson(); }
bool MainWindow::saveConfig(bool announce) {
    m_settings->collect();
    if (!m_loadError.isEmpty() && QFile::exists(m_store.filePath())) {
        const auto backup = m_store.filePath() + ".invalid-" + QDateTime::currentDateTimeUtc().toString("yyyyMMdd-HHmmss-zzz");
        if (!QFile::copy(m_store.filePath(), backup)) { m_toasts->show(ToastHost::Error, QStringLiteral("Réglages non enregistrés"), QStringLiteral("Impossible de préserver l'ancien fichier de réglages. Aucun changement n'a été écrit.")); return false; }
    }
    QString error;
    if (!m_store.save(m_config, error)) { m_toasts->show(ToastHost::Error, QStringLiteral("Réglages non enregistrés"), error); return false; }
    const bool changedFolder = m_saved.libraryPath != m_config.libraryPath, changedShortcut = m_saved.startMenuShortcut != m_config.startMenuShortcut, changedLogin = m_saved.launchAtLogin != m_config.launchAtLogin;
    const bool changedScreenshotKey = m_saved.screenshotHotkey != m_config.screenshotHotkey, changedRecordKey = m_saved.recordHotkey != m_config.recordHotkey, changedTheme = m_saved.theme != m_config.theme;
    const bool changedRegionKey = m_saved.regionHotkey != m_config.regionHotkey;
    const bool changedMarkKey = m_saved.bookmarkHotkey != m_config.bookmarkHotkey;
    const bool changedReplayKey = m_saved.activeProfile() && m_saved.activeProfile()->replay.hotkey != profile().replay.hotkey;
    if (m_saved.autoReplay != m_config.autoReplay || m_saved.replayGames != m_config.replayGames) qInfo("Replay automatique : %s, %lld jeu(x) suivi(s).", qUtf8Printable(m_config.autoReplay), qlonglong(m_config.replayGames.size()));
    m_loadError.clear(); m_saved = m_config; declareGames(m_saved.replayGames); m_settings->setSaved(m_saved); setWindowModified(false);
    if (changedRegionKey) m_regionHotkey->unbind();
    if (changedScreenshotKey) m_shotHotkey->unbind();
    if (changedMarkKey) m_markHotkey->unbind();
    if (changedRecordKey) m_recordHotkey->unbind();
    if (changedReplayKey) m_globalHotkey->unbind();
    refreshTray(); spreadMix(); if (changedScreenshotKey) bindScreenshotHotkey(true); if (changedRecordKey) bindRecordHotkey(true); if (changedMarkKey) bindMarkHotkey(true);
    if (changedRegionKey) bindRegionHotkey();
    if (changedTheme) refreshIcons(true);
    // Saved during a capture: the next clips go to the new folder, the replay answers its new key.
    if (changedFolder) m_replay->setDirectory(m_config.libraryPath);
    if (changedReplayKey && m_replay->replaying() && !m_globalHotkey->bind(m_settings->hotkey(), error)) m_toasts->show(ToastHost::Warn, QStringLiteral("Raccourci du replay indisponible"), error);
    if (changedShortcut && !m_programs.isEmpty() && !setStartMenuShortcut(m_programs, QCoreApplication::applicationFilePath(), m_saved.startMenuShortcut, error, m_themeIcon)) m_toasts->show(ToastHost::Warn, QStringLiteral("Menu Démarrer inchangé"), error);
    if (changedLogin && !m_loginLocation.isEmpty()) {
        if (setLoginStart(m_loginLocation, QCoreApplication::applicationFilePath(), m_saved.launchAtLogin, error)) qInfo("Lancement avec la session : %s.", m_saved.launchAtLogin ? "activé" : "retiré");
        else { qWarning("Lancement avec la session : %s", qUtf8Printable(error)); m_toasts->show(ToastHost::Warn, QStringLiteral("Lancement avec la session inchangé"), error); }
    }
    if (announce) m_toasts->show(ToastHost::Ok, QStringLiteral("Réglages enregistrés"), QStringLiteral("Ils s'appliquent aux prochains clips."));
    if (changedFolder) { refreshLibrary(); refreshOldCopies(); refreshScreenshots(); }
    updateCapture(); return true;
}
void MainWindow::revertConfig() {
    const bool folder = m_config.libraryPath != m_saved.libraryPath;
    m_config = m_saved; m_settings->load(); m_settings->setSaved(m_saved); setWindowModified(false); updateCapture();
    if (folder) { refreshLibrary(); refreshOldCopies(); refreshScreenshots(); }
}
void MainWindow::chooseLibraryFolder() {
    const auto state = m_replay->state();
    if (state == ReplayEngine::State::Starting || state == ReplayEngine::State::Running || state == ReplayEngine::State::Stopping) {
        m_toasts->show(ToastHost::Info, QStringLiteral("Le replay utilise ce dossier"), QStringLiteral("Arrêtez le replay avant de changer le dossier des clips.")); return;
    }
    const auto directory = QFileDialog::getExistingDirectory(this, QStringLiteral("Dossier des clips et captures d'écran"), m_config.libraryPath);
    if (directory.isEmpty()) return;
    const QString chosen = QDir::fromNativeSeparators(directory);
    if (m_pages->currentWidget() == m_library) {
        // This picker is also available on the empty library, outside Settings.
        // Commit just the folder. Never apply the rest of the pending form.
        AppConfig saved = m_saved; saved.libraryPath = chosen;
        QString error;
        if (!m_loadError.isEmpty() || !m_store.save(saved, error)) {
            m_toasts->show(ToastHost::Error, QStringLiteral("Dossier inchangé"),
                           m_loadError.isEmpty() ? error : m_loadError);
            return;
        }
        m_saved = saved;
        m_settings->setSaved(m_saved);
        m_replay->setDirectory(chosen);
    }
    m_settings->setFolder(chosen); m_settings->collect(); setWindowModified(dirty());
    if (m_pages->currentWidget() == m_library) {
        m_library->setLoading(true); refreshLibrary(); refreshOldCopies(); refreshScreenshots();
    }
}
void MainWindow::refreshLibrary() {
    m_library->setLibraryPath(m_saved.libraryPath);
    // Followed from the first reading on; a folder created since, by the first clip saved, is followed from then.
    m_folderWatch->watch(m_saved.libraryPath);
    if (m_scan->isRunning()) { m_rescanPending = true; return; }
    const auto directory = m_saved.libraryPath; m_scan->setFuture(QtConcurrent::run([directory] { return scanLibrary(directory); }));
}
void MainWindow::rebuildLibrary() {
    QList<LibraryItem> items; items.reserve(m_clips.size());
    for (const auto& clip : m_clips) items.append({clip, m_labels.isFavorite(clip.path), m_fresh.contains(clip.path)});
    m_library->setItems(items, m_config.discordLimitBytes); m_compressor->setClips(m_clips, m_config.discordLimitBytes); rebuildRail();
}
void MainWindow::refreshOldCopies() {
    if (m_shareScan->isRunning()) { m_shareRescanPending = true; return; }
    const auto directory = QDir(m_saved.libraryPath).filePath("Partage Discord"); m_shareScan->setFuture(QtConcurrent::run([directory] { return scanLibrary(directory, true); }));
}
void MainWindow::updateBusy() {
    // A library compressing in the background leaves the rest usable: only its own clips wait for it.
    const bool trashing = filesBusy(), sharing = m_batch->running() || (m_compress->busy() && m_compress->options().review);
    m_library->setBusy(trashing, sharing); m_shots->setBusy(trashing, false); m_compressor->setBusy(trashing || sharing || m_compress->busy()); m_editor->setSharingBusy(sharing || trashing);
}
void MainWindow::savedFeedback(const QString& path) {
    if (m_config.clipSavedSound) playClipSavedSound(m_config.clipSavedSoundId, m_config.clipSavedSoundVolume);
    // The game usually has the focus at this moment: the system notification is the one that will be seen.
    notifyCapture(QStringLiteral("Clip sauvegardé"), QFileInfo(path).completeBaseName());
}
void MainWindow::openCompressor(QStringList paths, int goal, bool fromEditor, bool library, bool quick) {
    m_library->review()->pause();
    if (m_compressDialog) { m_compressDialog->raise(); return; }
    if (filesBusy() || m_editor->exporting() || m_batch->running()) return;
    if(goal!=CompressorDialog::Discord && !paths.isEmpty()) {
        const auto count=paths.removeIf([this](const QString& path){return m_protected.contains(path);});
        if(count)m_toasts->show(ToastHost::Info,"Originaux protégés",QStringLiteral("%1 fichier(s) exclus de la compression. L’export Discord reste disponible.").arg(count));
        if(paths.isEmpty())return;
    }
    // A library compressing in the background is shown rather than a second compression started beside it.
    if (goal != CompressorDialog::Discord && m_compress->busy() && !paths.isEmpty()) {
        m_toasts->show(ToastHost::Info, QStringLiteral("Une compression est en cours"), QStringLiteral("Elle continue en arrière-plan ; les autres clips attendront sa fin."), {{QStringLiteral("Voir"), [this] { openCompressor({}, CompressorDialog::Space); }}}, QStringLiteral("compress"));
        return;
    }
    if (paths.isEmpty() && (m_compress->jobs().isEmpty() || m_compress->options().review)) return;
    CompressorDialog::Setup setup; setup.paths = paths; setup.goal = CompressorDialog::Goal(goal); setup.library = library; setup.volume = m_saved.playbackVolume; setup.capturing = m_replay->state() == ReplayEngine::State::Starting || m_replay->state() == ReplayEngine::State::Running;
    // From the editor, a Discord copy carries the edit when the clip was changed; saving room works on its file.
    if (fromEditor) { if (!m_editor->ready()) return; if (m_editor->touched()) { setup.editedInfo = m_editor->clipInfo(); setup.edited = m_editor->currentEdit(); setup.editedChanges = true; } }
    if (quick) {
        auto* review=m_library->review();
        if (paths.size()!=1 || !review->ready() || review->path()!=paths.first()) return;
        if (review->trimmed()) {
            setup.editedInfo=review->info(); setup.edited=review->edit(); setup.editedChanges=true;
        }
    }
    // Each clip leaves with the usual levels of its own game.
    const ShareOptions options{QString(), m_config.discordLimitBytes, m_config.discordCodec, m_config.discordAutoResize, m_saved.defaultMix, [this](const QString& path) { return mixForClip(path); }};
    CompressSettings settings; settings.level = m_saved.compressLevel; settings.processor = m_saved.compressProcessor;
    auto* dialog = new CompressorDialog(m_batch, m_compress, m_cache, setup, options, settings, this); m_compressDialog = dialog; dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &CompressorDialog::preferencesChosen, this, [this](qint64 bytes, const QString& codec, bool resize) {
        m_config.discordLimitBytes = m_saved.discordLimitBytes = bytes; m_config.discordCodec = m_saved.discordCodec = codec; m_config.discordAutoResize = m_saved.discordAutoResize = resize;
        QString error; if (!m_store.save(m_saved, error)) m_toasts->show(ToastHost::Warn, QStringLiteral("Préférences de partage non enregistrées"), error);
        m_settings->setSaved(m_saved); rebuildLibrary();
    });
    connect(dialog, &CompressorDialog::spaceSettingsChosen, this, [this](const CompressSettings& chosen) {
        if (chosen.level == m_saved.compressLevel && chosen.processor == m_saved.compressProcessor) return;
        m_config.compressLevel = m_saved.compressLevel = chosen.level; m_config.compressProcessor = m_saved.compressProcessor = chosen.processor;
        QString error; if (m_loadError.isEmpty() && !m_store.save(m_saved, error)) m_toasts->show(ToastHost::Warn, QStringLiteral("Préférences de compression non enregistrées"), error);
        m_settings->setSaved(m_saved);
    });
    connect(dialog, &CompressorDialog::copyRequested, this, &MainWindow::copyFiles);
    // Afterwards, never while the window itself is being destroyed with its dialog.
    connect(dialog, &QObject::destroyed, this, [this] {
        updateBusy(); updateNav(); refreshLibrary();
        QString error; if (std::exchange(m_volumeToSave, false) && m_loadError.isEmpty() && !m_store.save(m_saved, error)) m_toasts->show(ToastHost::Error, QStringLiteral("Volume non enregistré"), error);
        m_settings->setSaved(m_saved);
    }, Qt::QueuedConnection);
    dialog->open();
}
bool MainWindow::filesBusy() const { return m_trash->isRunning() || m_rename->isRunning() || m_move->isRunning(); }
QString MainWindow::filingFolder(const QString& path, const QString& game) const {
    const bool image = isImageFile(path); const auto root = image ? screenshotsDirectory(m_saved.libraryPath) : m_saved.libraryPath;
    if (!isInside(path, root)) return {};
    if (game.isEmpty()) {
        // Back where classifying took it from, as long as that is still in the library.
        const auto origin = m_labels.originOf(path);
        if (origin.isEmpty() || (!samePath(origin, root) && !isInside(origin, root)) || samePath(QFileInfo(path).absolutePath(), origin)) return {};
        return origin;
    }
    const auto folder = categoryFolder(root, game);
    // The folders the library keeps for itself never become a game's.
    if (!image) for (const auto& own : {QStringLiteral("Screenshots"), QStringLiteral("Partage Discord")}) if (QDir(folder).dirName().compare(own, Qt::CaseInsensitive) == 0) return {};
    // Already in the folder of its game, at any depth: it stays.
    return isInside(path, folder) ? QString() : folder;
}
void MainWindow::classifyClips(const QStringList& paths, const QString& game) {
    if (paths.isEmpty()) return;
    if (filesBusy() || m_editor->exporting() || m_batch->running() || m_shotEditor->saving()) { m_toasts->show(ToastHost::Info, QStringLiteral("Classement en attente"), QStringLiteral("Attendez la fin du traitement en cours.")); return; }
    if (std::any_of(paths.cbegin(), paths.cend(), [this](const QString& path) { return compressing(path); })) { m_toasts->show(ToastHost::Info, QStringLiteral("Clip en cours de compression"), QStringLiteral("Attendez la fin de sa compression, ou arrêtez-la depuis le Compresseur.")); return; }
    const auto name = game.trimmed().left(80); QList<Filed> plan; QList<FileMove> moves;
    for (const auto& path : paths) {
        const auto file = QFileInfo(path).absoluteFilePath(); plan.append({file, file, name});
        if (const auto folder = filingFolder(file, name); !folder.isEmpty()) moves.append({file, folder});
    }
    startFiling(plan, moves, false);
}
void MainWindow::startFiling(const QList<Filed>& plan, const QList<FileMove>& moves, bool automatic) {
    if (moves.isEmpty()) { finishFiling(plan, {}, automatic); return; }
    m_filing = plan; m_filingAutomatic = automatic;
    // The editor holds its clip open: it lets go for the time of the move, and opens the clip again after when it is shown.
    const auto open = m_editor->clipPath();
    if (!open.isEmpty() && std::any_of(moves.cbegin(), moves.cend(), [&open](const FileMove& move) { return samePath(move.from, open); })) { if (m_pages->currentWidget() == m_editor) m_reopenAfterMove = open; m_editor->suspend(); }
    m_library->releasePreview(); m_cache->setActive(false);
    auto analyses = m_editor->pendingAnalyses(); auto preview = m_cache->pending();
    m_move->setFuture(QtConcurrent::run([moves, analyses, preview]() mutable {
        for (auto& task : analyses) task.waitForFinished();
        if (preview.isStarted()) preview.waitForFinished();
        return moveFiles(moves);
    }));
    updateBusy();
}
void MainWindow::finishFiling(QList<Filed> plan, const FileMoves& result, bool automatic) {
    // What the window keeps for each file follows it to its new place.
    QHash<QString, QString> moved; bool marked = false;
    for (const auto& move : result.moved) {
        moved.insert(move.from, move.to);
        if(m_protected.remove(move.from)){m_protected.insert(move.to);marked=true;}
        if (m_marks.contains(move.from)) { m_marks.insert(move.to, m_marks.take(move.from)); if(m_markLabels.contains(move.from))m_markLabels.insert(move.to,m_markLabels.take(move.from)); marked = true; }
        m_editor->moveClip(move.from, move.to); m_shotEditor->moveImage(move.from, move.to);
        if (m_fresh.remove(move.from)) m_fresh.insert(move.to);
        if (m_freshShots.remove(move.from)) m_freshShots.insert(move.to);
    }
    if (marked) saveMarks();
    QStringList clips, shots; for (auto& filed : plan) { filed.to = moved.value(filed.from, filed.from); (isImageFile(filed.to) ? shots : clips).append(filed.to); }
    QString error; const bool labelled = m_labels.file(plan, error);
    if (!automatic) { m_selectAfterScan = clips; m_selectShotsAfterScan = shots; }
    refreshLibrary(); refreshScreenshots();
    if (const auto reopen = std::exchange(m_reopenAfterMove, QString()); !reopen.isEmpty()) openClip(moved.value(reopen, reopen));
    if (!labelled) { m_toasts->show(ToastHost::Error, QStringLiteral("Classement non enregistré"), error); return; }
    const int count = plan.size(), done = result.moved.size(), failed = result.errors.size();
    QStringList folders; for (const auto& move : result.moved) if (const auto folder = QStringLiteral("« %1 »").arg(QFileInfo(move.to).absoluteDir().dirName()); !folders.contains(folder) && folders.size() < 3) folders.append(folder);
    if (automatic) {
        if (done) m_toasts->show(ToastHost::Ok, done > 1 ? QStringLiteral("%1 fichiers classés rangés dans le dossier de leur jeu").arg(done) : QStringLiteral("Un fichier classé rangé dans le dossier de son jeu"),
            QStringLiteral("Classer un clip le range maintenant aussi dans le dossier du jeu. ") + (folders.size() > 1 ? QStringLiteral("Dossiers : ") : QStringLiteral("Dossier : ")) + folders.join(QStringLiteral(", ")) + '.');
        if (failed) m_toasts->show(ToastHost::Warn, failed > 1 ? QStringLiteral("%1 fichiers classés n'ont pas pu être rangés").arg(failed) : QStringLiteral("Un fichier classé n'a pas pu être rangé"),
            result.errors.first() + QStringLiteral("\n\nIls restent classés dans Clipsapp ; Clipsapp réessaiera au prochain lancement."));
        return;
    }
    if (failed) {
        m_toasts->show(ToastHost::Warn, failed > 1 ? QStringLiteral("%1 fichiers n'ont pas pu être déplacés").arg(failed) : QStringLiteral("Le fichier n'a pas pu être déplacé"),
            result.errors.first() + (failed > 1 ? QStringLiteral("\n\nIls sont classés dans Clipsapp et restent dans leur dossier actuel.") : QStringLiteral("\n\nIl est classé dans Clipsapp et reste dans son dossier actuel.")));
        return;
    }
    const bool images = std::all_of(plan.cbegin(), plan.cend(), [](const Filed& filed) { return isImageFile(filed.to); });
    const auto many = images ? QStringLiteral("screenshots") : QStringLiteral("clips"), one = images ? QStringLiteral("Screenshot") : QStringLiteral("Clip"); const auto name = plan.first().game;
    const auto title = name.isEmpty() ? (count > 1 ? QStringLiteral("%1 %2 rendus à leur dossier d'origine").arg(count).arg(many) : QStringLiteral("%1 rendu à son dossier d'origine").arg(one)) : (count > 1 ? QStringLiteral("%1 %2 classés dans « %3 »").arg(count).arg(many, name) : QStringLiteral("%1 classé dans « %2 »").arg(one, name));
    QString detail;
    if (name.isEmpty()) detail = done ? (done > 1 ? QStringLiteral("Les fichiers sont revenus là où ils étaient.") : QStringLiteral("Le fichier est revenu dans %1.").arg(folders.value(0))) : (count > 1 ? QStringLiteral("Ils reprennent le nom de leur dossier.") : QStringLiteral("Il reprend le nom de son dossier."));
    else detail = done ? (count > 1 ? QStringLiteral("Les fichiers sont dans le dossier %1.") : QStringLiteral("Le fichier est dans le dossier %1.")).arg(folders.join(QStringLiteral(", "))) : (count > 1 ? QStringLiteral("Ils étaient déjà dans le dossier du jeu.") : QStringLiteral("Il était déjà dans le dossier du jeu."));
    m_toasts->show(ToastHost::Ok, title, detail);
}
void MainWindow::fileClassifiedClips() {
    // Once a launch, when nothing else touches the files; otherwise at the next reading of the lists.
    if (m_classifiedFiled || !m_scanned || !m_imagesScanned || filesBusy() || m_editor->exporting() || m_batch->running() || m_compress->busy() || m_shotEditor->saving()) return;
    m_classifiedFiled = true; QList<Filed> plan; QList<FileMove> moves;
    for (const auto* list : {&m_clips, &m_images}) for (const auto& entry : *list) {
        const auto game = m_labels.gameFor(entry.path, {}); if (game.isEmpty()) continue;
        const auto folder = filingFolder(entry.path, game); if (folder.isEmpty()) continue;
        plan.append({entry.path, entry.path, game}); moves.append({entry.path, folder});
    }
    if (!moves.isEmpty()) startFiling(plan, moves, true);
}
void MainWindow::deleteClips(QStringList paths, bool confirmed, bool permanent) {
    if(m_pendingTrash && m_pendingTrash->isVisible())return;
    const auto protectedCount=paths.removeIf([this](const QString& path){return m_protected.contains(path);});
    if(protectedCount)m_toasts->show(ToastHost::Info,"Protection active",QStringLiteral("%1 fichier(s) protégés conservés.").arg(protectedCount));
    if (paths.isEmpty() || filesBusy() || m_editor->exporting() || m_batch->running()) return;
    if (std::any_of(paths.cbegin(), paths.cend(), [this](const QString& path) { return compressing(path); })) { m_toasts->show(ToastHost::Info, QStringLiteral("Clip en cours de compression"), QStringLiteral("Attendez la fin de sa compression, ou arrêtez-la depuis le Compresseur.")); return; }
    const bool copies = std::all_of(paths.begin(), paths.end(), [](const QString& path) { return path.endsWith(QStringLiteral(".discord.mp4"), Qt::CaseInsensitive); });
    if (!confirmed) { const auto answer = confirmTrash(this, paths, copies); if (answer == Deletion::Kept) return; permanent = answer == Deletion::Permanent; }
    // The real Windows recycle bin is never modified until the undo window
    // has closed. Drop the request on navigation, shutdown or file changes.
    if(!confirmed && !permanent && (m_pages->currentWidget()==m_library || m_pages->currentWidget()==m_shots)){
        QList<QPair<qint64,qint64>> identities;
        for(const auto& path:paths){QFileInfo f(path);identities.append({f.size(),f.lastModified().toMSecsSinceEpoch()});}
        auto* toast=m_toasts->show(ToastHost::Info,QStringLiteral("Corbeille dans 5 secondes"),
            QStringLiteral("%1 fichier(s) · Ctrl + Z pour annuler").arg(paths.size()),{{"Annuler",[]{}}},"trash",true);
        m_pendingTrash=toast;
        toast->setProperty("pendingTrash",true);
        QTimer::singleShot(5000,Qt::PreciseTimer,toast,[this,toast,paths,identities]{
            if(m_pendingTrash!=toast||!toast->isVisible()||isMinimized()||QApplication::activeModalWidget()) { toast->close();return; }
            m_pendingTrash=nullptr;toast->close();
            for(int i=0;i<paths.size();++i){
                QFileInfo f(paths[i]);
                if(!f.isFile()||f.size()!=identities[i].first||f.lastModified().toMSecsSinceEpoch()!=identities[i].second){
                    m_toasts->show(ToastHost::Warn,"Mise à la corbeille annulée","La sélection a changé sur le disque.");return;
                }
            }
            deleteClips(paths,true,false);
        });
        return;
    }
    if (paths.contains(m_editor->clipPath())) { m_editor->suspend(); setPage(Library); }
    if (m_shotEditor->saving()) { m_toasts->show(ToastHost::Info, QStringLiteral("Un instant"), QStringLiteral("L'image recadrée est en cours d'enregistrement.")); return; }
    m_library->releasePreview(); m_cache->setActive(false);
    // Deleted for good when asked: never through the trash operation, whatever it is.
    m_trashPermanent = permanent; const auto operation = permanent ? permanentDeletion() : m_trashOperation; auto analyses = m_editor->pendingAnalyses(); auto preview = m_cache->pending();
    m_trash->setFuture(QtConcurrent::run([paths, operation, analyses, preview]() mutable {
        // Readers may be finishing after cancellation. Waiting here keeps
        // file operations reliable without blocking the interface.
        for (auto& task : analyses) task.waitForFinished();
        if (preview.isStarted()) preview.waitForFinished();
        return trashClips(paths, operation);
    }));
    updateBusy();
}
void MainWindow::renameClip(const QString& path, const QString& name) {
    if (filesBusy() || m_editor->exporting() || m_batch->running() || compressing(path)) { m_toasts->show(ToastHost::Info, QStringLiteral("Renommage en attente"), QStringLiteral("Attendez la fin du traitement en cours.")); return; }
    // The editor holds the file open; it lets go for the time of the rename and opens the clip again after.
    // Left a moment ago, the clip may still be closing behind the interface: it is free before it is renamed.
    if (m_editor->clipPath() == path) { if (m_pages->currentWidget() == m_editor) m_reopenAfterRename = path; m_editor->suspend(); }
    m_renaming = path; m_library->releasePreview(); m_cache->setActive(false);
    auto analyses = m_editor->pendingAnalyses(); auto preview = m_cache->pending();
    m_rename->setFuture(QtConcurrent::run([path, name, analyses, preview]() mutable {
        for (auto& task : analyses) task.waitForFinished();
        if (preview.isStarted()) preview.waitForFinished();
        return renameClipFile(path, name);
    }));
    updateBusy();
}
// HEVC and AV1 are what saving room gives, and what Discord only plays with the decoding of the card:
// with it turned off, or on a phone, a friend sees a file to download. Said when such a clip is
// shared, with the way to an H.264 copy that plays everywhere; nothing is held back.
bool MainWindow::warnShared(const QStringList& paths, bool copied) {
    QStringList heavy;
    for (const auto& path : paths.mid(0, 30)) if (!isImageFile(path)) if (const auto codec = videoCodecOf(path); !codec.isEmpty() && codec != QLatin1String("h264")) heavy.append(path);
    if (heavy.isEmpty()) return false;
    const bool one = heavy.size() == 1;
    // Each clip concerned is named, with its format: among several clips sent at once, the warning says which. It does not stay on screen.
    const auto formatOf = [](const QString& path) { const auto codec = videoCodecOf(path); return codec == QLatin1String("av1") ? QStringLiteral("AV1") : codec == QLatin1String("hevc") ? QStringLiteral("HEVC") : codec.toUpper(); };
    const QFontMetrics metrics(uiFont(12)); QStringList lines;
    for (const auto& path : heavy.mid(0, 4)) { const auto format = formatOf(path); lines.append(QStringLiteral("• %1 · %2").arg(metrics.elidedText(QFileInfo(path).completeBaseName(), Qt::ElideMiddle, 214), format)); }
    if (heavy.size() > 4) lines.append(heavy.size() == 5 ? QStringLiteral("et 1 autre") : QStringLiteral("et %1 autres").arg(heavy.size() - 4));
    const auto title = !one ? QStringLiteral("%1 clips ne sont pas en H.264").arg(heavy.size()) : paths.size() > 1 ? QStringLiteral("Un clip de la sélection est en %1").arg(formatOf(heavy.first())) : QStringLiteral("Ce clip est en %1").arg(formatOf(heavy.first()));
    m_toasts->show(ToastHost::Warn, title, lines.join(QLatin1Char('\n')) + QStringLiteral("\n\n") + (copied ? QStringLiteral("Copié. ") : QString()) + QStringLiteral("Sur Discord mobile, ou sans l'accélération matérielle, %1 pas dans la conversation. Une copie en H.264 se lit partout.").arg(one ? QStringLiteral("il ne se lira") : QStringLiteral("ils ne se liront")),
        {{one ? QStringLiteral("Compresser pour Discord") : QStringLiteral("Les compresser pour Discord"), [this, heavy] { openCompressor(heavy, CompressorDialog::Discord); }}}, QStringLiteral("share"), false, 15000);
    return true;
}
void MainWindow::copyFiles(const QStringList& paths) {
    const auto urls = existingFileUrls(paths);
    if (urls.isEmpty()) { m_toasts->show(ToastHost::Warn, QStringLiteral("Fichiers introuvables"), QStringLiteral("Ils ont été déplacés ou supprimés.")); return; }
    auto* mime = new QMimeData; mime->setUrls(urls);
    // A single picture is also copied as an image: Discord, a chat or an image editor paste it as such.
    const bool picture = urls.size() == 1 && isImageFile(urls.first().toLocalFile());
    if (picture) { const QImage image(urls.first().toLocalFile()); if (!image.isNull()) mime->setImageData(image); }
    QApplication::clipboard()->setMimeData(mime);
    QStringList copied; for (const auto& url : urls) copied.append(url.toLocalFile());
    if (warnShared(copied, true)) return;
    m_toasts->show(ToastHost::Info, picture ? QStringLiteral("Image copiée") : urls.size() > 1 ? QStringLiteral("%1 fichiers copiés").arg(urls.size()) : QStringLiteral("Fichier copié"), QStringLiteral("Collez dans Discord avec Ctrl V."), {}, QStringLiteral("copy"));
}
void MainWindow::revealFile(const QString& path) {
#ifdef Q_OS_WIN
    if (QFileInfo::exists(path)) { QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,"), QDir::toNativeSeparators(path)}); return; }
#endif
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
}
void MainWindow::openClip(const QString& path) {
    if (path.isEmpty() || filesBusy() || m_editor->exporting()) return;
    if (!QFileInfo(path).isFile()) { m_toasts->show(ToastHost::Warn, QStringLiteral("Clip introuvable"), QStringLiteral("Le fichier a été déplacé ou supprimé.")); refreshLibrary(); return; }
    // The clip opens with the usual levels of its game.
    const auto game = gameOf(path); m_editor->setDefaultMix(mixForClip(path)); m_editor->setLighten(m_saved.editorLighten);
    const auto* review=m_library->review();
    const bool carry=review->ready() && review->path()==path && m_pages->currentWidget()==m_library;
    const auto position=carry?review->position():0;
    const bool trim=carry && review->trimmed();
    const auto edit=review->edit();
    const bool draft=trim && m_editor->hasDraft(QFileInfo(path).absoluteFilePath());
    m_fresh.remove(path); setPage(Editor); m_editor->setMarks(m_marks.value(path));m_editor->setMarkLabels(m_markLabels.value(path)); m_editor->openClip(path); m_editor->setGame(game);
    if(carry) m_editor->startFromLibrary(position,edit.startMs,trim && !draft?edit.endMs:0);
    if(draft) m_toasts->show(ToastHost::Info,QStringLiteral("Brouillon retrouvé"),QStringLiteral("Votre montage a été conservé. La coupe rapide reste disponible dans la bibliothèque."));
}
void MainWindow::viewImages(const QStringList& playlist, int index) {
    if (playlist.isEmpty() || index < 0 || index >= playlist.size() || filesBusy()) return;
    if (!QFileInfo(playlist[index]).isFile()) { m_toasts->show(ToastHost::Warn, QStringLiteral("Screenshot introuvable"), QStringLiteral("Le fichier a été déplacé ou supprimé.")); refreshScreenshots(); return; }
    if (!m_imageViewer) {
        m_imageViewer = new ImageViewer(this);
        connect(m_imageViewer, &ImageViewer::viewed, this, [this](const QString& path) { if (m_freshShots.remove(path)) rebuildScreenshots(); });
        connect(m_imageViewer, &ImageViewer::editRequested, this, &MainWindow::openScreenshot);
        connect(m_imageViewer, &ImageViewer::copyRequested, this, [this](const QString& path) { copyFiles({path}); });
        // Back from the full screen, the list shows the last picture seen.
        connect(m_imageViewer, &ImageViewer::closed, this, [this](const QString& path) { if (m_pages->currentWidget() == m_shots && !path.isEmpty()) m_shots->select({path}); });
    }
    m_imageViewer->open(playlist, index);
}
void MainWindow::refreshScreenshots() {
    const auto directory = screenshotsDirectory(m_saved.libraryPath); m_shots->setLibraryPath(directory);
    if (m_imageScan->isRunning()) { m_imageRescanPending = true; return; }
    m_imageScan->setFuture(QtConcurrent::run([directory] { return scanImages(directory); }));
}
void MainWindow::rebuildScreenshots() {
    QList<LibraryItem> items; items.reserve(m_images.size());
    for (const auto& image : m_images) items.append({image, m_labels.isFavorite(image.path), m_freshShots.contains(image.path)});
    m_shots->setItems(items, m_config.discordLimitBytes); rebuildRail();
}
void MainWindow::openScreenshot(QString path) {
    if (path.isEmpty() || filesBusy()) return;
    if (!QFileInfo(path).isFile()) { m_toasts->show(ToastHost::Warn, QStringLiteral("Screenshot introuvable"), QStringLiteral("Le fichier a été déplacé ou supprimé.")); refreshScreenshots(); return; }
    if (m_freshShots.remove(path)) rebuildScreenshots();
    setPage(ScreenshotView); m_shotEditor->openImage(path); m_shotEditor->setGame(gameOf(path));
}
void MainWindow::armShortcuts() { m_shortcutsArmed = true; bindScreenshotHotkey(true); bindRecordHotkey(true); bindMarkHotkey(true); bindRegionHotkey(); }
void MainWindow::bindMarkHotkey(bool announce) {
    if (!m_shortcutsArmed) return;
    QString error;
    if (!m_markHotkey->bind(QKeySequence::fromString(m_saved.bookmarkHotkey, QKeySequence::PortableText), error)) {
        qWarning("Signets : raccourci %s indisponible : %s", qUtf8Printable(m_saved.bookmarkHotkey), qUtf8Printable(error));
        if (announce) m_toasts->show(ToastHost::Warn, QStringLiteral("Raccourci des signets indisponible"), error, {{QStringLiteral("Voir les réglages"), [this] { m_settings->showTab(0); setPage(Settings); }}});
    }
}
void MainWindow::noteMark() {
    // Nothing is being kept: there is no clip to come for this moment to be in.
    if (!m_replay->replaying() && !m_replay->recording()) return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    // A key held, or pressed twice in a breath, sets one bookmark.
    if (!m_markTimes.isEmpty() && now - m_markTimes.last() < 500) return;
    m_markTimes.append(now); while (m_markTimes.size() > 500) m_markTimes.removeFirst();
    playClipSavedSound(QStringLiteral("beep"), m_saved.clipSavedSoundVolume);
    qInfo("Signets : un signet posé.");
}
void MainWindow::keepMarks(const QString& path, qint64 startedAt, qint64 endedAt) {
    if (path.isEmpty()) return;
    QList<qint64> marks; for (const auto time : std::as_const(m_markTimes)) if (time >= startedAt && time <= endedAt) marks.append(time - startedAt);
    if (marks.isEmpty()) return;
    m_marks.insert(path, marks); saveMarks(); qInfo("Signets : %lld gardé(s) avec %s.", qlonglong(marks.size()), qUtf8Printable(QFileInfo(path).fileName()));
}
void MainWindow::loadMarks() {
    QFile file(QDir(m_configDirectory).filePath(QStringLiteral("clip-marks.json"))); if (!file.open(QIODevice::ReadOnly) || file.size() > 8 * 1024 * 1024) return;
    const auto doc=QJsonDocument::fromJson(file.readAll()).object();
    for(const auto& item:doc.value("protected").toArray())if(!item.toString().isEmpty())m_protected.insert(item.toString());
    const auto clips=doc.value("clips").toObject();
    const auto labels=doc.value("labels").toObject();
    for(auto clip=labels.begin();clip!=labels.end();++clip) {
        const auto entries=clip.value().toObject();
        for(auto it=entries.begin();it!=entries.end();++it)m_markLabels[clip.key()][it.key().toLongLong()]=it.value().toString().left(100);
    }
    for (auto clip = clips.begin(); clip != clips.end(); ++clip) { QList<qint64> marks; for (const auto& value : clip.value().toArray()) marks.append(qint64(value.toDouble())); if (!marks.isEmpty()) m_marks.insert(clip.key(), marks.mid(0, 200)); }
}
bool MainWindow::saveMarks() {
    QJsonObject clips; for (auto clip = m_marks.cbegin(); clip != m_marks.cend(); ++clip) { QJsonArray marks; for (const auto mark : clip.value()) marks.append(double(mark)); clips.insert(clip.key(), marks); }
    QSaveFile file(QDir(m_configDirectory).filePath(QStringLiteral("clip-marks.json"))); if (!file.open(QIODevice::WriteOnly)) return false;
    QJsonObject labels;
    for(auto clip=m_markLabels.cbegin();clip!=m_markLabels.cend();++clip){
        QJsonObject entries;
        for(auto it=clip.value().cbegin();it!=clip.value().cend();++it)if(!it.value().isEmpty())entries.insert(QString::number(it.key()),it.value());
        if(!entries.isEmpty())labels.insert(clip.key(),entries);
    }
    const auto data=QJsonDocument(QJsonObject{{"version", 3},{"clips", clips},{"labels",labels},
        {"protected",QJsonArray::fromStringList(m_protected.values())}}).toJson(QJsonDocument::Compact);
    return data.size()<=8*1024*1024 && file.write(data)==data.size() && file.commit();
}
void MainWindow::announceLabSettings() {
    m_toasts->show(ToastHost::Info, QStringLiteral("Bienvenue dans Clipsapp Lab"),
        QStringLiteral("Les réglages de Clipsapp ont été repris. Les prochains changements resteront propres à Lab."), {}, {}, true);
}
void MainWindow::bindRecordHotkey(bool announce) {
    if (!m_shortcutsArmed) return;
    QString error;
    if (!m_recordHotkey->bind(QKeySequence::fromString(m_saved.recordHotkey, QKeySequence::PortableText), error)) {
        qWarning("Enregistrement : raccourci %s indisponible : %s", qUtf8Printable(m_saved.recordHotkey), qUtf8Printable(error));
        if (announce) m_toasts->show(ToastHost::Warn, QStringLiteral("Raccourci de l'enregistrement indisponible"), error, {{QStringLiteral("Voir les réglages"), [this] { m_settings->showTab(0); setPage(Settings); }}});
    }
}
void MainWindow::toggleRecording() {
    if (m_replay->recording()) { m_recordStopAskedAt = QDateTime::currentMSecsSinceEpoch(); m_replay->stopRecording(); updateCapture(); return; }
    QString error;
    switch (m_replay->state()) {
    case ReplayEngine::State::Running: if (!m_replay->startRecording(error)) m_toasts->show(ToastHost::Error, QStringLiteral("L'enregistrement n'a pas démarré"), error); break;
    // Asked while the replay starts, it begins as soon as the capture runs.
    case ReplayEngine::State::Starting: m_replay->recordWhenRunning(); break;
    case ReplayEngine::State::Stopping: m_toasts->show(ToastHost::Info, QStringLiteral("La capture s'arrête"), QStringLiteral("Relancez l'enregistrement dans un instant.")); break;
    // Nothing runs: the capture starts for the recording alone, without a replay, and stops with it.
    case ReplayEngine::State::Idle: case ReplayEngine::State::Error:
        if (m_pages->currentWidget() == m_onboarding || !ReplayEngine::supported()) return;
        startCapture(ReplayEngine::Purpose::Recording);
        break;
    }
    updateCapture();
}
void MainWindow::bindScreenshotHotkey(bool announce) {
    if (!m_shortcutsArmed) return;
    QString error;
    if (!m_shotHotkey->bind(QKeySequence::fromString(m_saved.screenshotHotkey, QKeySequence::PortableText), error)) {
        qWarning("Screenshots : raccourci %s indisponible : %s", qUtf8Printable(m_saved.screenshotHotkey), qUtf8Printable(error));
        if (announce) m_toasts->show(ToastHost::Warn, QStringLiteral("Raccourci des screenshots indisponible"), error, {{QStringLiteral("Voir les réglages"), [this] { m_settings->showTab(0); setPage(Settings); }}});
    }
}
void MainWindow::bindRegionHotkey() {
    if (!m_shortcutsArmed) return;
    QString error;
    const auto key = QKeySequence::fromString(m_saved.regionHotkey, QKeySequence::PortableText);
    if ((!m_saved.regionHotkey.isEmpty() && (key.count()!=1 || !windowsVirtualKey(key[0]))) || !m_regionHotkey->bind(key, error)) {
        const auto info = QStringLiteral("%1 est indisponible. Libérez la touche dans Windows ou dans les autres applications, puis réessayez, ou choisissez une autre touche.").arg(m_saved.regionHotkey == QStringLiteral("Print") ? QStringLiteral("Impr. écran") : m_saved.regionHotkey);
        m_settings->regionAvailability(info);
        m_toasts->show(ToastHost::Warn, QStringLiteral("Capture de zone"), info);
    } else m_settings->regionAvailability({});
}
void MainWindow::captureRegion() {
#ifdef Q_OS_WIN
    if (m_regionOverlay || m_shotTask->isRunning() || !m_saved.activeProfile()) return;
    auto* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen) screen = QGuiApplication::primaryScreen();
    if (m_captureNotice) m_captureNotice->close();
    const auto frozen = screen ? screen->grabWindow(0).toImage() : QImage();
    if (frozen.isNull()) {
        m_toasts->show(ToastHost::Warn, QStringLiteral("Capture de zone indisponible"), QStringLiteral("Impossible de lire cet écran. Essayez le mode fenêtré sans bordure."));
        return;
    }
    const auto& active = *m_saved.activeProfile();
    auto game = active.gameName.trimmed();
    if (game.isEmpty() && active.detectGame) {
        const auto monitors = windowsMonitors();
        for (const auto& monitor : monitors) {
            if (monitor.device.compare(screen->name(), Qt::CaseInsensitive) != 0) continue;
            game = detectCapturedGame(monitorTargetId(monitor));
            break;
        }
    }
    if (game.isEmpty()) game = active.name;
    const auto place = categoryFolder(screenshotsDirectory(m_saved.libraryPath), game);
    auto* overlay = new RegionCapture(frozen, screen); m_regionOverlay = overlay;
    connect(this,&QObject::destroyed,overlay,&QWidget::close);
    connect(overlay,&RegionCapture::selected,this,[this,place](const QImage& image){
        const auto path = QDir(place).filePath(capturedFileName(QFileInfo(place).fileName(),QStringLiteral("png")));
        m_shotLabel.clear();
        m_shotTask->setFuture(QtConcurrent::run([image,place,path]{
            QSaveFile file(path);
            if (image.isNull() || !QDir().mkpath(place) || !file.open(QIODevice::WriteOnly) || !image.save(&file,"PNG") || !file.commit())
                return QStringLiteral("!Impossible d'enregistrer la zone sélectionnée dans ") + QDir::toNativeSeparators(place);
            return path;
        }));
    });
    overlay->show(); overlay->raise(); overlay->activateWindow();
#endif
}
void MainWindow::takeScreenshot(bool wholeScreen) {
#ifdef Q_OS_WIN
    if (m_regionOverlay || m_shotTask->isRunning() || !m_saved.activeProfile()) return;
    const auto& active = *m_saved.activeProfile();
    if (m_captureNotice) m_captureNotice->close();
    // What the replay captures; a window that is not open gives way to the main screen.
    const auto target = wholeScreen ? QString() : active.video.targetId; const auto* screen = mainScreen(); const auto fallback = screen ? screen->id : QString();
    if (target.isEmpty() && fallback.isEmpty()) { m_toasts->show(ToastHost::Warn, QStringLiteral("Aucun écran à prendre"), QStringLiteral("Choisissez l'écran ou la fenêtre dans Réglages › Capture.")); return; }
    // Named and filed like the clips: the game set in the profile, or the one in front.
    auto game = active.gameName.trimmed(); if (game.isEmpty() && active.detectGame) game = detectCapturedGame(target.isEmpty() ? fallback : target);
    if (game.isEmpty()) game = active.name;
    const auto place = categoryFolder(screenshotsDirectory(m_saved.libraryPath), game); const auto folder = QFileInfo(place).fileName(); const auto path = QDir(place).filePath(capturedFileName(folder, QStringLiteral("png")));
    const bool cursor = active.video.captureCursor; m_shotLabel.clear();
    m_shotTask->setFuture(QtConcurrent::run([target, fallback, cursor, path] {
        QString error; QImage image = target.isEmpty() ? QImage() : captureScreenImage(target, cursor, error);
        if (image.isNull() && !fallback.isEmpty() && fallback != target) { QString second; image = captureScreenImage(fallback, cursor, second); if (image.isNull()) error = second; }
        if (image.isNull()) return QStringLiteral("!") + error;
        if (!QDir().mkpath(QFileInfo(path).absolutePath()) || !image.save(path, "PNG")) return QStringLiteral("!Impossible d'écrire ") + QDir::toNativeSeparators(path);
        return path;
    }));
#else
    m_toasts->show(ToastHost::Info, QStringLiteral("Screenshots indisponibles"), QStringLiteral("La capture Linux arrivera avec PipeWire et le portail KDE."));
#endif
}
void MainWindow::screenshotFromClip(const QString& path, qint64 positionMs, const QRect& crop) {
    if (m_regionOverlay || m_shotTask->isRunning()) { m_toasts->show(ToastHost::Info, QStringLiteral("Un instant"), QStringLiteral("Le screenshot précédent est en cours d'enregistrement.")); return; }
    // Filed with the game of the clip; a clip without one leaves its pictures at the top of the folder.
    const auto game = gameOf(path); const auto folder = safeGameFolder(game.isEmpty() ? QFileInfo(path).completeBaseName() : game);
    const QDir root(screenshotsDirectory(m_saved.libraryPath)); const auto target = (game.isEmpty() ? root : QDir(root.filePath(folder))).filePath(capturedFileName(folder, QStringLiteral("png")));
    // A game whose name does not suit a folder keeps it as a classification.
    m_shotLabel = !game.isEmpty() && folder != game ? game : QString();
    m_shotTask->setFuture(QtConcurrent::run([path, positionMs, crop, target] {
        try {
            std::atomic_bool stop{false}; ClipReader reader(path, false);
            // The image as the clip holds it, pixel for pixel: left to itself, the reader hands out the light image of an editing preview, 1280 × 720 at most.
            reader.setFrameOutput({reader.info().size, {}, false});
            const auto time = std::clamp<qint64>(positionMs, 0, std::max<qint64>(0, reader.info().durationMs - 1)); reader.seek(time); reader.readUntil(time + 1, stop, true);
            auto image = reader.frameAt(time); if (image.isNull()) return QStringLiteral("!Cette image du clip n'a pas pu être lue.");
            if (crop.isValid() && crop != image.rect()) image = image.copy(crop.intersected(image.rect()));
            if (!QDir().mkpath(QFileInfo(target).absolutePath()) || !image.save(target, "PNG")) return QStringLiteral("!Impossible d'écrire ") + QDir::toNativeSeparators(target);
            return target;
        } catch (const std::exception& error) { return QStringLiteral("!") + QString::fromUtf8(error.what()); }
    }));
}
void MainWindow::notifyCapture(const QString& title,const QString& detail) {
    if (!m_saved.clipSavedNotification || isActiveWindow()) return;
    if (!m_saved.studioNotification) {
        if (QSystemTrayIcon::isSystemTrayAvailable()) {
            m_tray->show(); m_tray->showMessage(title,detail,QSystemTrayIcon::NoIcon,3000);
        }
        return;
    }
    // One static, non-interactive window per event. No polling, game hook or animation.
    class Notice final : public QWidget {
        QString heading, subtitle;
    public:
        Notice(QWidget* parent,QString title,QString detail)
          : QWidget(parent,Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
                           Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput),
            heading(title), subtitle(detail) {
            setObjectName("studio-notice"); setFixedSize(342,76);
            setAttribute(Qt::WA_ShowWithoutActivating); setAttribute(Qt::WA_TransparentForMouseEvents);
            setAttribute(Qt::WA_QuitOnClose,false); setAttribute(Qt::WA_DeleteOnClose);
        }
        void paintEvent(QPaintEvent*) override {
            QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
            p.fillRect(rect(),tk::raised); p.fillRect(0,0,4,height(),tk::accent);
            paintLogo(p,QRectF(18,21,34,34));
            p.setFont(uiFont(15,QFont::DemiBold)); p.setPen(tk::text);
            p.drawText(65,32,p.fontMetrics().elidedText(heading,Qt::ElideRight,260));
            p.setFont(uiFont(13)); p.setPen(tk::text2);
            p.drawText(65,54,p.fontMetrics().elidedText(subtitle,Qt::ElideMiddle,260));
        }
    };
    if (m_captureNotice) m_captureNotice->close();
    auto* screen=QGuiApplication::screenAt(QCursor::pos());
    if (!screen) screen=QGuiApplication::primaryScreen();
    if (!screen) return;
    auto* notice=new Notice(nullptr,title,detail); m_captureNotice=notice;
    connect(this,&QObject::destroyed,notice,&QWidget::close);
    const QRect room=screen->availableGeometry();
    notice->setScreen(screen);
    notice->move(room.right()-notice->width()-22,room.bottom()-notice->height()-22);
    notice->show();
    QTimer::singleShot(3000,notice,&QWidget::close);
}
void MainWindow::screenshotDone() {
    const auto result = m_shotTask->result();
    if (result.startsWith(QLatin1Char('!'))) {
        qWarning("Screenshot non enregistré : %s", qUtf8Printable(result.mid(1)));
        m_toasts->show(ToastHost::Error, QStringLiteral("Le screenshot n'a pas été pris"), result.mid(1)); return;
    }
    qInfo("Screenshot enregistré dans %s.", qUtf8Printable(result));
    if (!m_shotLabel.isEmpty()) { QString error; m_labels.setGame(result, std::exchange(m_shotLabel, QString()), error); }
    if (m_saved.screenshotSound) playClipSavedSound(m_saved.screenshotSoundId, m_saved.screenshotSoundVolume);
    notifyCapture(QStringLiteral("Screenshot enregistré"), QFileInfo(result).completeBaseName());
    m_freshShots.insert(result);
    if (m_pages->currentWidget()==m_shots && m_shots->selectedPaths().size()<2)
        m_selectShotsAfterScan={result};
    refreshScreenshots();
    const auto size = QImageReader(result).size();
    m_toasts->show(ToastHost::Ok, QStringLiteral("Screenshot enregistré"), QStringLiteral("%1 · %2 × %3").arg(QFileInfo(result).completeBaseName()).arg(size.width()).arg(size.height()),
        {{QStringLiteral("Ouvrir"), [this, result] { openScreenshot(result); }},
         {QStringLiteral("Voir dans le dossier"), [this,result] { revealFile(result); }},
         {QStringLiteral("Galerie"), [this,result] {
             setPage(Screenshots);
             if (!m_shots->revealFile(result)) { m_selectShotsAfterScan={result}; refreshScreenshots(); }
         }}}, QStringLiteral("camera"));
}
void MainWindow::viewClips(const QStringList& playlist, int index, bool fromEditor) {
    if (playlist.isEmpty() || index < 0 || index >= playlist.size() || filesBusy()) return;
    if (!QFileInfo(playlist[index]).isFile()) { m_toasts->show(ToastHost::Warn, QStringLiteral("Clip introuvable"), QStringLiteral("Le fichier a été déplacé ou supprimé.")); refreshLibrary(); return; }
    if (!m_viewer) {
        m_viewer = new ClipViewer(this); m_viewer->setVolume(m_saved.playbackVolume); m_viewer->setDefaultMix(m_saved.defaultMix); m_viewer->setMixLookup([this](const QString& path) { return mixForClip(path); });
        connect(m_viewer, &ClipViewer::viewed, this, [this](const QString& path) { if (m_fresh.remove(path)) rebuildLibrary(); });
        // Back from the full screen, the editor is where the viewing stopped.
        connect(m_viewer, &ClipViewer::closed, this, [this](const QString& path, qint64 position) {
            if (m_pages->currentWidget() == m_editor && m_editor->clipPath() == path) m_editor->showPosition(position);
            if (m_pages->currentWidget()==m_library && m_library->review()->path()==path) m_library->review()->follow(position);
            // The level chosen while watching is the one the next viewing starts with.
            if (m_viewer->volume() == m_saved.playbackVolume) return;
            m_config.playbackVolume = m_saved.playbackVolume = m_viewer->volume();
            // A settings file that could not be read is left as it is until the settings are saved on purpose.
            if (!m_loadError.isEmpty()) return;
            QString error; if (!m_store.save(m_saved, error)) m_toasts->show(ToastHost::Error, QStringLiteral("Volume non enregistré"), error);
            m_settings->setSaved(m_saved);
        });
    }
    if (fromEditor) { if (!m_editor->ready()) return; m_editor->pausePlayback(); m_viewer->open(playlist, index, m_editor->currentEdit(), m_editor->position()); }
    else {
        auto* review=m_library->review();
        review->pause();
        if(review->ready() && review->path()==playlist[index]) m_viewer->open(playlist,index,review->edit(),review->position());
        else m_viewer->open(playlist,index);
    }
}
void MainWindow::followUpdates(const QString& repository, const QUrl& feed) {
    if (feed.isValid()) m_updates->setFeed(feed); else m_updates->setRepository(repository);
    m_settings->setUpdates(m_updates->enabled(), m_updates->currentVersion());
    // The first launch is for the welcome page; the question waits for the next one.
    if (m_updates->enabled() && m_saved.checkUpdates && !m_firstLaunch) QTimer::singleShot(feed.isValid() ? 0 : 4000, m_updates, [this] { m_updates->check(); });
}
void MainWindow::announceUpdated(const QString& previousVersion) {
    QTimer::singleShot(800,this,[this,previousVersion]{
        if(isVisible() && m_pages->currentWidget()==m_library)openJournal(previousVersion);
        else m_toasts->show(ToastHost::Ok,"Clipsapp est à jour",QString("Version %1 installée").arg(CLIPSAPP_VERSION),
            {{"Voir les nouveautés",[this,previousVersion]{openJournal(previousVersion);}}});
    });
}
void MainWindow::showChangelog() {
    if(m_pages->currentWidget()==m_journal){setPage(m_previousPage);return;}
    openJournal({});
}
void MainWindow::openJournal(QString previous) {
    if(m_pages->currentWidget()==m_onboarding)return;
    const auto current=Page(m_pages->currentIndex());
    if(current!=Journal)m_previousPage=current==Editor?Library:current==ScreenshotView?Screenshots:current;
    // The local cover reuses a cached thumbnail. Never decode or bundle private footage for this page.
    QImage cover;
    for(const auto& clip:m_clips){
        const auto* cached=m_cache->preview(ThumbnailCache::keyFor(clip.path,clip.size,clip.modified));
        if(cached && !cached->image.isNull()){cover=cached->image;break;}
    }
    m_journal->openInstalled(cover,previous);
    setPage(Journal);
}
void MainWindow::refreshUpdateButton() {
    using State = UpdateService::State; const auto state = m_updates->state(); const auto version = m_updates->info().version.toString();
    QString text;
    if (state == State::Available || state == State::Failed) text = QStringLiteral("Mise à jour %1").arg(version);
    else if (state == State::Downloading) text = QStringLiteral("Téléchargement %1 %").arg(qRound(m_updates->progress() * 100));
    else if (state == State::Unpacking) text = QStringLiteral("Préparation…");
    else if (state == State::Ready) text = QStringLiteral("Redémarrer · %1").arg(version);
    // Checking again does not take away an update already found.
    else if (state == State::Checking && m_updateButton->isVisible()) return;
    if (!text.isEmpty() && text != m_updateButton->text()) m_updateButton->setText(text);
    m_updateButton->setVisible(!text.isEmpty());
    m_updateButton->setToolTip(state == State::Ready ? QStringLiteral("La nouvelle version est prête : redémarrer Clipsapp pour l'utiliser") : QStringLiteral("Télécharger la nouvelle version"));
}
void MainWindow::showUpdate() {
    using State = UpdateService::State;
    if (m_updates->info().version.isNull() || findChild<QDialog*>("update-dialog")) return;
    ModalDialog dialog(this, 520); dialog.setObjectName("update-dialog");
    dialog.setHeading(QStringLiteral("Clipsapp %1 est disponible").arg(m_updates->info().version.toString()), QStringLiteral("Vous utilisez la version %1.").arg(m_updates->currentVersion()), new IconBox(QStringLiteral("save"), tk::accent, tk::accentSoft));
    // What the version brings is shown after the restart, by the version itself: here, only how to get it.
    dialog.body()->setSpacing(12);
    auto* status = label({}, "small", true); status->setObjectName("update-status"); dialog.body()->addWidget(status);
    auto* bar = new Bar; bar->setObjectName("update-progress"); dialog.body()->addWidget(bar);
    auto* page = new Button(QStringLiteral("open"), QStringLiteral("Page de la version"), Button::Ghost); page->setVisible(m_updates->info().page.isValid()); dialog.footerLeft()->addWidget(page);
    auto* stop = new Button(QStringLiteral("Annuler le téléchargement"), Button::Ghost); stop->setObjectName("update-cancel");
    auto* later = new Button(QStringLiteral("Plus tard")); later->setObjectName("update-later");
    auto* action = new Button(QString(), Button::Primary); action->setObjectName("update-action");
    dialog.footer()->addWidget(stop); dialog.footer()->addWidget(later); dialog.footer()->addWidget(action);
    const auto refresh = [this, status, bar, stop, later, action, &dialog] {
        const auto state = m_updates->state(); const auto& info = m_updates->info(); const bool working = state == State::Downloading || state == State::Unpacking;
        // Closing the dialog never stops a download: it goes on, and the side bar shows where it is.
        bar->setVisible(working); stop->setVisible(working); action->setVisible(!working && state != State::Idle && state != State::Checking); later->setText(working ? QStringLiteral("Continuer en arrière-plan") : QStringLiteral("Plus tard"));
        status->setStyleSheet(state == State::Failed ? QStringLiteral("color: %1;").arg(tk::danger.name()) : QString());
        if (state == State::Available) { status->setText(QStringLiteral("Téléchargement de %1 depuis GitHub, puis un redémarrage de Clipsapp. Vos clips et vos réglages ne sont pas touchés.").arg(formatBytes(info.bytes))); action->setText(QStringLiteral("Télécharger")); }
        else if (state == State::Downloading) { status->setText(QStringLiteral("Téléchargement : %1 sur %2").arg(formatBytes(m_updates->receivedBytes()), formatBytes(info.bytes))); bar->setValue(m_updates->progress()); }
        else if (state == State::Unpacking) { status->setText(QStringLiteral("Archive vérifiée. Préparation de la nouvelle version…")); bar->setValue(1); }
        else if (state == State::Ready) {
            const bool replay = m_replay->state() == ReplayEngine::State::Running || m_replay->state() == ReplayEngine::State::Starting;
            status->setText(QStringLiteral("La version %1 est prête. Clipsapp doit redémarrer pour l'utiliser.").arg(info.version.toString()) + (replay ? QStringLiteral(" Le replay s'arrêtera : sauvegardez d'abord le clip en cours si vous y tenez.") : QString()));
            action->setText(QStringLiteral("Redémarrer et installer"));
        } else if (state == State::Failed) { status->setText(m_updates->error()); action->setText(QStringLiteral("Réessayer")); }
        else if (state == State::Idle) dialog.reject();
        dialog.refit();
    };
    connect(m_updates, &UpdateService::changed, &dialog, refresh); refresh();
    connect(page, &QPushButton::clicked, &dialog, [this] { QDesktopServices::openUrl(m_updates->info().page); });
    connect(stop, &QPushButton::clicked, &dialog, [this] { m_updates->cancel(); });
    connect(later, &QPushButton::clicked, &dialog, &QDialog::reject);
    connect(action, &QPushButton::clicked, &dialog, [this, &dialog] { if (m_updates->state() == State::Ready) dialog.done(2); else m_updates->download(); });
    later->setDefault(true); later->setFocus();
    if (dialog.exec() == 2) installUpdate();
}
void MainWindow::installUpdate() {
    // Nothing is replaced while files are being written or settings wait for an answer: the restart must have nothing to ask.
    if (filesBusy()) { m_toasts->show(ToastHost::Info, QStringLiteral("Un instant"), QStringLiteral("Des fichiers sont en cours de traitement.")); return; }
    if (m_batch->running() || m_compress->busy() || m_editor->exporting()) { m_toasts->show(ToastHost::Warn, QStringLiteral("Mise à jour reportée"), QStringLiteral("Un export ou une compression est en cours. Relancez l'installation quand il sera terminé.")); return; }
    if (dirty()) { m_toasts->show(ToastHost::Warn, QStringLiteral("Mise à jour reportée"), QStringLiteral("Des réglages ne sont pas enregistrés. Enregistrez-les ou annulez-les, puis relancez l'installation.")); return; }
    QString error; if (!m_updates->install(error)) { m_toasts->show(ToastHost::Error, QStringLiteral("Mise à jour non installée"), error); return; }
    m_relaunch = true; m_restartPending = false; m_replay->stop(); close();
}
void MainWindow::spreadMix() { m_editor->setDefaultMix(mixForClip(m_editor->clipPath())); if (m_viewer) m_viewer->setDefaultMix(m_saved.defaultMix); }
void MainWindow::adoptMix(const TrackMix& mix) {
    // The habit starts again from the new levels: what led to them, and what was refused, is forgotten.
    m_config.defaultMix = m_saved.defaultMix = mix; m_config.mixHistory = m_saved.mixHistory = {}; m_config.mixDeclined = m_saved.mixDeclined = {}; m_mixAsked.clear();
    QString error; if (m_loadError.isEmpty() && !m_store.save(m_saved, error)) m_toasts->show(ToastHost::Warn, QStringLiteral("Volumes habituels non enregistrés"), error);
    m_settings->load(); m_settings->setSaved(m_saved); spreadMix();
}
QString MainWindow::mixText(const TrackMix& from, const TrackMix& to) const {
    QStringList parts;
    for (auto track = to.cbegin(); track != to.cend(); ++track) {
        if (std::abs(track.value() - from.value(track.key(), 1)) < 0.01) continue;
        // Tracks are kept by their folded name: the profile gives back the way it is written.
        QString name = track.key(); for (const auto& known : m_saved.profiles) for (const auto& candidate : known.tracks) if (mixKey(candidate.name) == track.key()) name = candidate.name;
        parts.append(QStringLiteral("%1 à %2 %").arg(name).arg(qRound(track.value() * 100)));
    }
    return parts.size() > 1 ? parts.mid(0, parts.size() - 1).join(QStringLiteral(", ")) + QStringLiteral(" et ") + parts.last() : parts.join(QString());
}
void MainWindow::learnMix(const TrackMix& levels, const QString& game) {
    if (levels.isEmpty() || !m_loadError.isEmpty()) return;
    // A clip without a game teaches the usual levels; a clip of a game, those of its game alone.
    if (game.isEmpty()) {
        rememberExport(m_saved.mixHistory, levels); m_config.mixHistory = m_saved.mixHistory;
        QString error; m_store.save(m_saved, error); m_settings->setSaved(m_saved);
        const auto proposal = suggestedMix(m_saved.mixHistory, m_saved.defaultMix, m_saved.mixDeclined);
        // Asked once: a question left unanswered is not put again before the habit changes.
        if (!proposal || (!m_mixAsked.isEmpty() && m_mixAskedGame.isEmpty() && sameMix(*proposal, m_mixAsked))) return;
        m_mixAsked = *proposal; m_mixAskedGame.clear(); const auto mix = *proposal;
        m_toasts->show(ToastHost::Info, QStringLiteral("En faire vos volumes habituels ?"), QStringLiteral("Vous réglez souvent %1. Les prochains clips s'ouvriraient ainsi ; les enregistrements ne changent pas.").arg(mixText(m_saved.defaultMix, mix)), {
            {QStringLiteral("Appliquer"), [this, mix] { adoptMix(mix); }},
            {QStringLiteral("Non merci"), [this, mix] {
                m_config.mixDeclined = m_saved.mixDeclined = mix; m_config.mixHistory = m_saved.mixHistory = {};
                QString failure; if (m_loadError.isEmpty()) m_store.save(m_saved, failure); m_settings->setSaved(m_saved);
            }}}, QStringLiteral("speaker"));
        return;
    }
    rememberExport(m_saved.gameMixHistory[game], levels); m_config.gameMixHistory = m_saved.gameMixHistory;
    QString error; m_store.save(m_saved, error); m_settings->setSaved(m_saved);
    const auto current = mixForGame(m_saved.defaultMix, m_saved.gameMixes, game);
    const auto proposal = suggestedMix(m_saved.gameMixHistory.value(game), current, m_saved.gameMixDeclined.value(game));
    if (!proposal || (!m_mixAsked.isEmpty() && m_mixAskedGame == game && sameMix(*proposal, m_mixAsked))) return;
    m_mixAsked = *proposal; m_mixAskedGame = game; const auto mix = *proposal;
    m_toasts->show(ToastHost::Info, QStringLiteral("Des volumes à part pour %1 ?").arg(game), QStringLiteral("Sur les clips %1, vous réglez souvent %2. Tous les clips %1 s'ouvriraient ainsi ; ceux des autres jeux ne changent pas.").arg(game, mixText(current, mix)), {
        {QStringLiteral("Appliquer à %1").arg(game), [this, game, mix] { adoptGameMix(game, mix); }},
        {QStringLiteral("Non merci"), [this, game, mix] {
            m_config.gameMixDeclined[game] = mix; m_saved.gameMixDeclined[game] = mix; m_config.gameMixHistory.remove(game); m_saved.gameMixHistory.remove(game);
            QString failure; if (m_loadError.isEmpty()) m_store.save(m_saved, failure); m_settings->setSaved(m_saved);
        }}}, QStringLiteral("speaker"));
}
void MainWindow::adoptGameMix(const QString& game, const TrackMix& mix) {
    // Only what differs from the usual levels is the game's own: a usual level changed later still reaches its other tracks.
    TrackMix own; for (auto track = mix.cbegin(); track != mix.cend(); ++track) if (std::abs(track.value() - m_saved.defaultMix.value(track.key(), 1)) >= 0.01) own.insert(track.key(), track.value());
    for (auto* config : {&m_config, &m_saved}) {
        if (own.isEmpty()) config->gameMixes.remove(game); else config->gameMixes.insert(game, own);
        config->gameMixHistory.remove(game); config->gameMixDeclined.remove(game);
    }
    m_mixAsked.clear(); m_mixAskedGame.clear();
    QString error; if (m_loadError.isEmpty() && !m_store.save(m_saved, error)) m_toasts->show(ToastHost::Warn, QStringLiteral("Volumes non enregistrés"), error);
    m_settings->load(); m_settings->setSaved(m_saved); spreadMix();
}
QString MainWindow::gameOf(const QString& path) const {
    if (path.isEmpty()) return {};
    QString game; for (const auto* list : {&m_clips, &m_images}) for (const auto& entry : *list) if (entry.path == path) game = entry.game;
    // Not listed yet: its classification, or the folder it lies in under its kind.
    if (game.isEmpty()) {
        const auto root = isImageFile(path) ? screenshotsDirectory(m_saved.libraryPath) : m_saved.libraryPath;
        const auto parts = QDir(root).relativeFilePath(path).split('/');
        game = m_labels.gameFor(path, parts.size() > 1 && parts.first() != QStringLiteral("..") ? parts.first() : QString());
    }
    return game == unclassified ? QString() : game;
}
TrackMix MainWindow::mixForClip(const QString& path) const { return mixForGame(m_saved.defaultMix, m_saved.gameMixes, gameOf(path)); }
bool MainWindow::compressing(const QString& path) const {
    if (!m_compress->busy()) return false;
    const auto key = QFileInfo(path).absoluteFilePath();
    for (const auto& job : m_compress->jobs()) if ((job.state == CompressJob::Pending || job.state == CompressJob::Running || job.state == CompressJob::Review) && job.source.compare(key, Qt::CaseInsensitive) == 0) return true;
    return false;
}void MainWindow::manageStartMenu(const QString& programsDirectory) {
    m_programs = programsDirectory; m_settings->setStartMenu(!m_programs.isEmpty()); m_onboarding->setStartMenu(!m_programs.isEmpty());
    // A folder that was moved leaves its shortcut pointing nowhere: it is drawn again. One that
    // leads to another copy of the application is that copy's own, and is left alone.
    QString error; if (!m_programs.isEmpty() && m_saved.startMenuShortcut && !m_firstLaunch && !startMenuShortcutWorks(m_programs)) setStartMenuShortcut(m_programs, QCoreApplication::applicationFilePath(), true, error, m_themeIcon);
    // Its icon is that of the theme; again only when the shortcut is this copy's.
    else if (!m_programs.isEmpty() && m_saved.startMenuShortcut && QFileInfo(QFileInfo(startMenuShortcut(m_programs)).symLinkTarget()) == QFileInfo(QCoreApplication::applicationFilePath())) setShortcutIcon(startMenuShortcut(m_programs), m_themeIcon);
}
void MainWindow::refreshIcons(bool files) {
    // The window, the taskbar and the notification area take the logo in the colors of the theme.
    const auto logo = appIcon(); QApplication::setWindowIcon(logo); setWindowIcon(logo); m_tray->setIcon(logo);
    if (!files) return;
    // The Start menu shows it through a file: the program's own icon cannot change while it runs.
    m_themeIcon = writeThemeIcon(m_configDirectory);
    if (!m_programs.isEmpty() && m_saved.startMenuShortcut) setShortcutIcon(startMenuShortcut(m_programs), m_themeIcon);
}
void MainWindow::manageLoginStart(const QString& location) {
    m_loginLocation = location; m_settings->setLoginStart(!m_loginLocation.isEmpty());
    // As with the shortcut: a folder that was moved leaves an entry that starts nothing, and it is written again.
    QString error; if (!m_loginLocation.isEmpty() && m_saved.launchAtLogin && !m_firstLaunch && !loginStartWorks(m_loginLocation)) setLoginStart(m_loginLocation, QCoreApplication::applicationFilePath(), true, error);
}
bool MainWindow::startInTray() {
    // Asked to show itself in front at the opening of the session, it does.
    if (m_firstLaunch || m_saved.launchVisible || !m_saved.closeToTray || !QSystemTrayIcon::isSystemTrayAvailable()) return false;
    m_trayStart = true; refreshTray(); m_replay->setWindowMode(CaptureWindow::Tray); return true;
}
void MainWindow::beginAutoReplay(bool atLogin) {
    m_autoArmed = true; m_auto.setMode(m_saved.autoReplay); m_autoWatch->start();
    // At the opening of the session, the graphics driver and the audio devices are given time to be there.
    if (m_auto.launched() == AutoReplay::Action::Start) QTimer::singleShot(atLogin ? 10000 : 1000, this, [this] { if (m_saved.autoReplay == QLatin1String("launch")) startAutomatically(QStringLiteral("lancement de Clipsapp")); });
    QTimer::singleShot(atLogin ? 10000 : 1000, this, [this] { autoReplayTick(); });
}
void MainWindow::announceCrash(const QString& report) {
    qWarning("La session précédente s'est arrêtée brutalement : rapport %s.", qUtf8Printable(QFileInfo(report).fileName()));
    m_toasts->show(ToastHost::Warn, QStringLiteral("Clipsapp s'est fermé brutalement la dernière fois"), QStringLiteral("Un rapport est gardé sur ce PC. Si vous signalez le problème, joignez-y le diagnostic."),
        {{QStringLiteral("Copier le diagnostic"), [this] { copyDiagnostic(); }}});
}
void MainWindow::quitWhenClosed() { m_quitOnClose = true; }
void MainWindow::quit() { m_quitting = true; close(); }
void MainWindow::surface() {
    setWindowState(windowState() & ~Qt::WindowMinimized); show(); raise(); activateWindow();
}
void MainWindow::refreshTray() {
    const auto state = m_replay->state(); const bool running = state == ReplayEngine::State::Running;
    const bool replaying = m_replay->replaying();
    m_traySave->setEnabled(running && replaying && m_replay->stats().seconds > 0 && !m_replay->exporting());
    m_trayToggle->setText(replaying ? QStringLiteral("Arrêter le replay") : QStringLiteral("Démarrer le replay"));
    m_trayToggle->setEnabled(state != ReplayEngine::State::Stopping && m_pages->currentWidget() != m_onboarding);
    const bool recording = m_replay->recording();
    m_trayRecord->setText(recording ? QStringLiteral("Arrêter l'enregistrement") : QStringLiteral("Démarrer un enregistrement"));
    m_trayRecord->setEnabled(recording || (state != ReplayEngine::State::Stopping && m_pages->currentWidget() != m_onboarding && ReplayEngine::supported()));
    // Written only when it changes: this is asked twice a second while the capture runs, and each writing goes to Windows.
    const auto tip = appName() + (recording && replaying ? QStringLiteral(" · replay et enregistrement en cours") : recording ? QStringLiteral(" · enregistrement en cours") : replaying ? QStringLiteral(" · replay en cours") : QStringLiteral(" · replay arrêté"));
    if (m_tray->toolTip() != tip) m_tray->setToolTip(tip);
    // The icon is there from the moment the window is on screen, since the window may then hide
    // behind it. Otherwise it only comes with the notification of a saved clip.
    if (m_saved.closeToTray && QSystemTrayIcon::isSystemTrayAvailable() && !testAttribute(Qt::WA_DontShowOnScreen)) { if (isVisible() || m_trayStart) m_tray->show(); }
    else if (!m_saved.clipSavedNotification) m_tray->hide();
}
// The bar of the replay was left as it was while the window was hidden: it is brought up to date.
void MainWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    if(!m_rail) return;
    m_rail->setFixedWidth(90);
    if(m_pages && (m_pages->currentWidget()==m_editor || m_pages->currentWidget()==m_shotEditor))m_rail->setVisible(width()>=1360);
    for(auto* item:{m_clipsNav,m_shotsNav,m_compressNav,m_settingsNav})nav(item)->stretch(false);
}
void MainWindow::showEvent(QShowEvent* event) {
    QMainWindow::showEvent(event);
    m_replay->setWindowMode(isMinimized() ? CaptureWindow::Minimized : CaptureWindow::Visible);
    m_cache->setBackground(isMinimized()); updateCapture();
}
void MainWindow::hideEvent(QHideEvent* event) {
    m_library->releasePreview();
    m_cache->setBackground(true); QMainWindow::hideEvent(event);
    m_replay->setWindowMode(!isHidden() && isMinimized() ? CaptureWindow::Minimized :
        m_tray->isVisible() && m_saved.closeToTray ? CaptureWindow::Tray : CaptureWindow::Hidden);
}
void MainWindow::closeEvent(QCloseEvent* event) {
    if(m_pendingTrash)m_pendingTrash->close();
    // Closing the window leaves the replay running behind the notification area. Only "Quitter",
    // in the menu of its icon, or an update being installed, ends the application from there.
    // The welcome page is not left that way: a first launch that is closed starts again.
    const bool quitting = std::exchange(m_quitting, false) || m_relaunch;
    if (!quitting && !m_firstLaunch && m_saved.closeToTray && m_tray->isVisible()) {
        event->ignore(); if (m_editor->ready()) m_editor->pausePlayback(); hide();
        m_replay->setWindowMode(CaptureWindow::Tray);
        if (!m_saved.trayNoticeShown) {
            m_tray->showMessage(QStringLiteral("Clipsapp reste ouvert"), QStringLiteral("Le replay continue ici, près de l'horloge. Pour fermer l'application : clic droit sur l'icône, puis Quitter."), QSystemTrayIcon::NoIcon, 8000);
            m_saved.trayNoticeShown = m_config.trayNoticeShown = true; m_settings->setSaved(m_saved);
            QString error; if (m_loadError.isEmpty()) m_store.save(m_saved, error);
        }
        return;
    }
    // Asked to quit from its icon, a hidden window comes back only if it has something to say.
    if (isHidden() && (filesBusy() || m_batch->running() || m_compress->busy() || dirty())) surface();
    if (filesBusy()) { m_toasts->show(ToastHost::Info, QStringLiteral("Un instant"), QStringLiteral("Des fichiers sont en cours de traitement.")); event->ignore(); return; }
    if (m_compress->busy() && choose(this, "quit-compress-prompt", QStringLiteral("Une compression est en cours"), QStringLiteral("Quitter l'arrête. Les clips déjà compressés le restent ; celui en cours garde son original."), {QStringLiteral("Continuer"), QStringLiteral("Quitter quand même")}, -1, 0) != 1) { event->ignore(); return; }
    if (m_batch->running() && choose(this, "quit-batch-prompt", QStringLiteral("Une copie Discord est en cours"), QStringLiteral("Quitter l'arrête, et les copies temporaires sont effacées."), {QStringLiteral("Continuer le lot"), QStringLiteral("Quitter quand même")}, -1, 0) != 1) { event->ignore(); return; }
    if (dirty()) {
        const int choice = choose(this, "unsaved-settings-prompt", QStringLiteral("Des réglages ne sont pas enregistrés"), QStringLiteral("Les enregistrer avant de fermer ?"), {QStringLiteral("Annuler"), QStringLiteral("Ne pas enregistrer"), QStringLiteral("Enregistrer")}, 2, 2);
        if (choice <= 0 || (choice == 2 && !saveConfig(false))) { event->ignore(); return; }
    }
    m_tray->hide(); event->accept();
    // A window hidden behind its icon is not counted by Qt when it closes: the application ends here.
    if (m_quitOnClose) QCoreApplication::quit();
}
QJsonObject MainWindow::smokeReport() const {
    const auto& catalog = m_settings->catalog();
    return {{"version", CLIPSAPP_VERSION}, {"configPath", m_store.filePath()}, {"profiles", m_config.profiles.size()}, {"microphones", catalog.microphones.size()}, {"applications", catalog.applications.size()}, {"outputs", catalog.outputs.size()}, {"videoTargets", catalog.videoTargets.size()}, {"captureImplemented", ReplayEngine::supported()}, {"configurationError", m_loadError}};
}
void MainWindow::toggleCapture() { if (m_replay->replaying()) stopCapture(); else startCapture(); }
// The replay only: a recording under way goes on.
void MainWindow::stopCapture() { m_restartPending = false; m_auto.stoppedByUser(); m_replay->stopReplay(); updateCapture(); }
void MainWindow::startCapture(ReplayEngine::Purpose purpose) {
    const auto state = m_replay->state(); const bool replay = purpose == ReplayEngine::Purpose::Replay;
    QString error;
    // The capture already runs for a recording: the replay joins it.
    if (replay && (state == ReplayEngine::State::Starting || state == ReplayEngine::State::Running) && !m_replay->replaying()) {
        if (!m_globalHotkey->bind(m_settings->hotkey(), error)) { m_toasts->show(ToastHost::Error, QStringLiteral("Le replay n'a pas démarré"), error); return; }
        m_replay->startReplay(); m_auto.started(false); updateCapture(); return;
    }
    if (state == ReplayEngine::State::Starting || state == ReplayEngine::State::Running || state == ReplayEngine::State::Stopping) return;
    if (!saveConfig(false)) return;
    m_replayError.clear();
    if ((replay && !m_globalHotkey->bind(m_settings->hotkey(), error)) || !m_replay->start(profile(), m_saved.libraryPath, error, purpose)) {
        m_globalHotkey->unbind(); qWarning("%s : non démarré : %s", replay ? "Replay" : "Enregistrement", qUtf8Printable(error));
        m_toasts->show(ToastHost::Error, replay ? QStringLiteral("Le replay n'a pas démarré") : QStringLiteral("L'enregistrement n'a pas démarré"), error, {{QStringLiteral("Voir les réglages"), [this] { m_settings->showTab(0); setPage(Settings); }}});
    } else if (replay) m_auto.started(false);
    updateCapture();
}
const SourceTarget* MainWindow::mainScreen() const {
    const SourceTarget* screen = nullptr;
    for (const auto& target : m_settings->catalog().videoTargets) if (target.id.startsWith(QLatin1String("screen:")) && (!screen || target.label.endsWith(QStringLiteral("principal")))) screen = &target;
    return screen;
}
bool MainWindow::startAutomatically(const QString& reason) {
    const auto state = m_replay->state();
    // A recording alone already captures: the replay joins it, with the profile it runs on.
    if ((state == ReplayEngine::State::Starting || state == ReplayEngine::State::Running) && !m_replay->replaying() && m_saved.activeProfile()) {
        QString error;
        if (!m_globalHotkey->bind(QKeySequence::fromString(m_saved.activeProfile()->replay.hotkey, QKeySequence::PortableText), error)) { m_auto.failed(); return false; }
        qInfo("Replay automatique : démarrage pendant l'enregistrement, %s.", qUtf8Printable(reason));
        m_replay->startReplay(); m_auto.started(true); updateCapture(); return true;
    }
    if (state == ReplayEngine::State::Starting || state == ReplayEngine::State::Running || state == ReplayEngine::State::Stopping) return false;
    // Settings being changed are the user's: the replay waits until they are saved or cancelled.
    if (m_firstLaunch || m_pages->currentWidget() == m_onboarding || dirty() || m_replay->exporting() || !ReplayEngine::supported() || !m_saved.activeProfile()) return false;
    // The saved profile, on a screen: a window chosen in the settings may not be open at this moment.
    auto chosen = *m_saved.activeProfile();
    if (!chosen.video.targetId.startsWith(QLatin1String("screen:"))) {
        const auto* screen = mainScreen();
        if (!screen) { qWarning("Replay automatique : aucun écran à enregistrer."); m_auto.failed(); return false; }
        chosen.video.targetId = screen->id; chosen.video.targetLabel = screen->label;
    }
    qInfo("Replay automatique : démarrage, %s.", qUtf8Printable(reason));
    QString error; m_replayError.clear();
    if (!m_globalHotkey->bind(QKeySequence::fromString(chosen.replay.hotkey, QKeySequence::PortableText), error) || !m_replay->start(chosen, m_saved.libraryPath, error)) {
        m_globalHotkey->unbind(); m_auto.failed(); qWarning("Replay automatique : non démarré : %s", qUtf8Printable(error));
        m_toasts->show(ToastHost::Error, QStringLiteral("Le replay automatique n'a pas démarré"), error, {{QStringLiteral("Voir les réglages"), [this] { m_settings->showTab(0); setPage(Settings); }}});
        updateCapture(); return false;
    }
    m_auto.started(true); updateCapture(); return true;
}
void MainWindow::autoReplayTick() {
    if (!m_autoArmed) return;
    m_auto.setMode(m_saved.autoReplay);
    const bool games = m_saved.autoReplay == QLatin1String("games") && !m_saved.replayGames.isEmpty();
    const auto running = games ? runningPrograms(m_saved.replayGames) : QStringList();
    // A capture for a recording alone is no replay: the games may still start one.
    const bool busy = m_replay->replaying() || m_replay->state() == ReplayEngine::State::Stopping;
    switch (m_auto.tick(!running.isEmpty(), busy, QDateTime::currentMSecsSinceEpoch())) {
    case AutoReplay::Action::Start: {
        const auto game = gameNameFromApplication(running.first(), {}); const auto name = game.isEmpty() ? QFileInfo(running.first()).completeBaseName() : game;
        if (!startAutomatically(QStringLiteral("%1 est ouvert").arg(name))) break;
        // The game has the screen: the notification of the system is what says the replay is on.
        if (!isActiveWindow() && m_saved.clipSavedNotification) {
            const auto hotkey = shortcutText(m_saved.activeProfile()->replay.hotkey);
            notifyCapture(QStringLiteral("Replay actif pour %1").arg(name), hotkey.isEmpty() ? QStringLiteral("Les %1 dernières secondes sont gardées.").arg(m_saved.activeProfile()->replay.durationSeconds) : QStringLiteral("%1 sauvegarde les %2 dernières secondes.").arg(hotkey).arg(m_saved.activeProfile()->replay.durationSeconds));
        }
        break;
    }
    case AutoReplay::Action::Stop:
        qInfo("Replay automatique : arrêt, plus aucun jeu suivi n'est ouvert depuis %lld s.", qlonglong(AutoReplay::graceMs / 1000)); m_replay->stopReplay(); break;
    case AutoReplay::Action::None: break;
    }
}
void MainWindow::copyDiagnostic() {
    if (std::exchange(m_diagnosing, true)) return;
    // The load of the processor and of the card is measured over one second, aside: the window stays free meanwhile.
    QtConcurrent::run([] { return measureLoad(1000); }).then(this, [this](const MachineLoad& load) {
        m_diagnosing = false; int findings = 0; auto* mime = new QMimeData; mime->setText(diagnosticText(load, &findings)); QApplication::clipboard()->setMimeData(mime);
        m_toasts->show(ToastHost::Ok, QStringLiteral("Diagnostic copié"), !findings ? QStringLiteral("Collez-le dans votre signalement. Le nom de votre dossier personnel y est remplacé par ~.") : QStringLiteral("%1 en tête. Collez-le dans votre signalement ; le nom de votre dossier personnel y est remplacé par ~.").arg(findings > 1 ? QStringLiteral("%1 points à regarder y figurent").arg(findings) : QStringLiteral("Un point à regarder y figure")), {}, QStringLiteral("copy"));
    });
}
QString MainWindow::diagnosticText(const MachineLoad& load, int* count) {
    return diagnosticReport(m_saved,*m_replay,load,m_replayError,count);
}
void MainWindow::saveReplay() {
    m_saveAskedAt = QDateTime::currentMSecsSinceEpoch();
    QString error; if (!m_replay->save(error)) m_toasts->show(ToastHost::Warn, QStringLiteral("Rien à sauvegarder pour l'instant"), error);
}
void MainWindow::captureWholeScreen() {
    // Capturing a window makes Windows draw its yellow border; a whole screen has none.
    const auto* screen = mainScreen();
    if (!screen) { m_toasts->show(ToastHost::Warn, QStringLiteral("Aucun écran disponible"), QStringLiteral("Choisissez la cible dans Réglages › Capture.")); return; }
    // Changing the target restarts the capture: a recording under way would be cut in two.
    if (m_replay->recording()) { m_toasts->show(ToastHost::Info, QStringLiteral("Enregistrement en cours"), QStringLiteral("Arrêtez l'enregistrement pour changer ce qui est capturé.")); return; }
    profile().video.targetId = screen->id; profile().video.targetLabel = screen->label;
    m_settings->load(); m_restartPending = true; m_replay->stop();
    m_toasts->show(ToastHost::Info, QStringLiteral("Capture de l'écran entier"), QStringLiteral("Le replay redémarre sur %1. Le buffer repart de zéro.").arg(targetName(profile().video)));
}
QString MainWindow::targetName(const VideoSettings& video) const {
    if (video.targetId.isEmpty()) return QStringLiteral("aucune cible choisie");
    // A screen by the number Windows gives it, which begins its label (« Écran 2 · … »); a label written
    // before 0.8.5 held its device, whose number ends it.
    if (video.targetId.startsWith(QLatin1String("screen:"))) {
        const auto name = video.targetLabel.section(QStringLiteral(" · "), 0, 0);
        static const QRegularExpression numbered(QStringLiteral("^Écran (\\d+)$")), digits(QStringLiteral("(\\d+)\\D*$"));
        if (numbered.match(name).hasMatch()) return name;
        const auto match = digits.match(name); return match.hasMatch() ? QStringLiteral("Écran %1").arg(match.captured(1)) : QStringLiteral("Écran");
    }
    return video.targetLabel.section(QStringLiteral(" · "), 0, 0).left(40);
}
void MainWindow::updateCapture() {
    const auto state = m_replay->state(); const auto stats = m_replay->stats(); const auto& p = profile();
    const bool busy = state == ReplayEngine::State::Starting || state == ReplayEngine::State::Running || state == ReplayEngine::State::Stopping;
    if (state == ReplayEngine::State::Idle && m_restartPending) { m_restartPending = false; QMetaObject::invokeMethod(this, [this] { startCapture(); }, Qt::QueuedConnection); }
    m_settings->setLocked(busy);
    const bool sharedEncoder = busy && m_replay->history() && m_replay->history()->encoderBusy();
    if (sharedEncoder || (busy && stats.lost > 0.02)) m_compress->setCaptureBusy(true);
    else if (!busy || stats.lost < 0.005) m_compress->setCaptureBusy(false);
    // The key that saves a clip belongs to the replay alone, not to a recording without it.
    m_settings->gamepad()->setBindings(m_saved,m_shortcutsArmed && m_replay->replaying(),m_shortcutsArmed);
    if (!m_replay->replaying()) m_globalHotkey->unbind();
    // Hidden near the clock, as it is while a game runs, the window has nobody to show the seconds of the
    // replay to: its bar is not written again twice a second. Showing the window brings it up to date.
    if (!isVisible() || isMinimized()) { refreshTray(); return; }
    QSet<QString> tracks; for (const auto& source : p.sources) if (source.enabled) tracks.insert(source.trackId);
    ReplayView view; view.capacity = p.replay.durationSeconds; view.hotkey = p.replay.hotkey; view.seconds = stats.seconds; view.bytes = stats.bytes; view.onDisk = p.replay.storage == QLatin1String("disk"); view.saving = m_replay->exporting();
    view.state = state == ReplayEngine::State::Starting ? ReplayView::Starting : state == ReplayEngine::State::Running ? ReplayView::Running : state == ReplayEngine::State::Stopping ? ReplayView::Stopping : state == ReplayEngine::State::Error ? ReplayView::Error : ReplayView::Idle;
    view.profileSummary = QStringLiteral("Profil %1 · %2 · %3 dernières secondes · %4 piste%5").arg(p.name, targetName(p.video)).arg(p.replay.durationSeconds).arg(tracks.size()).arg(tracks.size() > 1 ? "s" : "");
    // Stopped, the replay says what will start it by itself.
    if (m_autoArmed && m_saved.autoReplay == QLatin1String("games") && !m_saved.replayGames.isEmpty() && !m_auto.held()) {
        QStringList names; for (const auto& game : m_saved.replayGames.mid(0, 3)) { const auto name = gameNameFromApplication(game, {}); names << (name.isEmpty() ? QFileInfo(game).completeBaseName() : name); }
        if (m_saved.replayGames.size() > 3) names << QStringLiteral("…");
        view.profileSummary = QStringLiteral("Démarre tout seul avec %1 · %2").arg(names.join(QStringLiteral(", ")), view.profileSummary);
    }
    if (stats.effectiveFps > 0) {
        const auto rate = [](double v) { return QString::number(v, 'f', 1).replace('.', ','); };
        view.cadenceHint = QStringLiteral("Capture récente · %1 i/s sur %2 demandées\n%3 nouvelles images/s · %4 répétitions/s · %5 échéances manquées/s\nLa cadence du jeu peut être différente.")
            .arg(rate(stats.effectiveFps)).arg(p.video.fps).arg(rate(stats.freshFps))
            .arg(rate(std::max(0.,stats.effectiveFps-stats.freshFps)), rate(p.video.fps * stats.lost));
    }
    const auto format = stats.effectiveFps > 0
        ? QStringLiteral("%1p · %2/%3 i/s").arg(p.video.height).arg(QString::number(stats.effectiveFps, 'f', 1).replace('.', ',')).arg(p.video.fps)
        : QStringLiteral("%1p %2 FPS").arg(p.video.height).arg(p.video.fps);
    if (state == ReplayEngine::State::Starting) view.liveSummary = QStringLiteral("Préparation de l'encodeur · %1").arg(targetName(p.video));
    else { const auto game = m_replay->clipGameName(); QStringList parts; if (!game.isEmpty()) parts << (p.gameName.trimmed().isEmpty() && p.detectGame && game != p.name ? game + QStringLiteral(" détecté") : game); parts << format; if (!stats.encoder.isEmpty()) parts << stats.encoder; view.liveSummary = parts.join(QStringLiteral(" · ")); }
    view.warning = stats.warning; view.warningTitle = QStringLiteral("bordure Windows visible"); view.canFixWarning = false;
    // A device unplugged silences its track, and the replay goes on: what is missing is said until it is back.
    if (!stats.silent.isEmpty()) {
        view.canFixWarning = false; view.warningTitle = stats.silent.size() > 1 ? QStringLiteral("sources audio absentes") : QStringLiteral("source audio absente");
        view.warning = (stats.silent.size() > 1 ? QStringLiteral("%1 : leurs pistes restent silencieuses jusqu'au retour des périphériques.") : QStringLiteral("%1 : sa piste reste silencieuse jusqu'au retour du périphérique.")).arg(stats.silent.join(QStringLiteral(", ")));
    }
    // Images given up come before the border: a clip that stutters is the worse of the two.
    if (stats.lost > 0.02) {
        view.warningTitle = QStringLiteral("images perdues"); view.canFixWarning = false;
        view.warning = QStringLiteral("À %1 FPS, %2 % des images ont été perdues ces 5 dernières secondes. Voir Réglages → Général → Sur ce PC.").arg(p.video.fps).arg(qRound(stats.lost * 100));
    }
    // A screen gone, by a sleep or a cable, comes first. Another screen stands in for it when there is one:
    // the clips show that screen until the one chosen is back.
    if (!stats.standIn.isEmpty()) {
        view.warningTitle = QStringLiteral("écran remplacé"); view.canFixWarning = false;
        view.warning = QStringLiteral("%1 ne répond plus : la capture continue sur %2 et reviendra d'elle-même sur %1 à son retour.").arg(targetName(p.video), stats.standIn);
    }
    // Without any other screen, the capture waits for it and starts again by itself.
    if (stats.screenLost) {
        view.warningTitle = QStringLiteral("écran perdu"); view.canFixWarning = false;
        view.warning = QStringLiteral("%1 ne répond plus. La capture reprend d'elle-même dès son retour ; en attendant, le replay et l'enregistrement gardent une image noire.").arg(targetName(p.video));
    }
    view.error = m_replayError.isEmpty() ? QStringLiteral("La capture s'est interrompue. Les clips déjà sauvegardés ne sont pas touchés.") : m_replayError;
    const bool onboarding = m_pages->currentWidget() == m_onboarding;
    view.canStart = ReplayEngine::supported() && !m_replay->exporting() && !onboarding; view.canSave = state == ReplayEngine::State::Running && m_replay->replaying() && stats.seconds > 0;
    view.blockedReason = !ReplayEngine::supported() ? QStringLiteral("La capture Linux arrivera avec PipeWire et le portail KDE.") : onboarding ? QStringLiteral("Terminez la configuration pour démarrer") : QString();
    view.replay = m_replay->replaying(); view.recording = m_replay->recording(); view.recordingSeconds = stats.recordingSeconds; view.recordingBytes = stats.recordingBytes; view.recordHotkey = m_saved.recordHotkey;
    view.canRecord = ReplayEngine::supported() && !onboarding;
    m_strip->apply(view); refreshTray();
    m_library->setReplayHint(QKeySequence::fromString(p.replay.hotkey, QKeySequence::PortableText), p.replay.durationSeconds, view.canStart, m_replay->replaying());
    m_shots->setScreenshotHint(QKeySequence::fromString(m_saved.screenshotHotkey, QKeySequence::PortableText));
}
bool MainWindow::smokeCheck(QString& error) {
    const int originalFps = profile().video.fps, probe = originalFps == 30 ? 60 : 30;
    m_settings->setFps(probe); m_settings->collect();
    if (profile().video.fps != probe || !dirty()) { error = QStringLiteral("Le formulaire ne met pas à jour le profil."); return false; }
    if (!m_store.save(m_config, error)) return false;
    AppConfig loaded; if (!m_store.load(loaded, error) || loaded.activeProfile()->video.fps != probe) { error = QStringLiteral("Le formulaire sauvegardé n'a pas été retrouvé."); return false; }
    m_settings->setFps(originalFps); m_settings->collect();
    if (!m_store.save(m_config, error)) return false;
    m_saved = m_config; declareGames(m_saved.replayGames); m_settings->setSaved(m_saved); setWindowModified(false);
    return true;
}
bool MainWindow::writePreviews(const QString& directory, QString& error) {
    if (!QDir().mkpath(directory)) { error = QStringLiteral("Impossible de créer le dossier des aperçus."); return false; }
    const auto capture = [this, &directory, &error](const QString& name) {
        QApplication::processEvents();
        if (!grab().save(QDir(directory).filePath(name), "PNG")) { error = QStringLiteral("Impossible d'écrire l'aperçu : ") + name; return false; }
        return true;
    };
    const auto current = Page(m_pages->currentIndex());
    setPage(Library); if (!capture("library.png")) return false;
    setPage(Compressor); if (!capture("compressor.png")) return false;
    setPage(Settings); m_settings->showTab(0); if (!capture("settings-capture.png")) return false;
    m_settings->showTab(1); if (!capture("settings-audio.png")) return false;
    m_settings->showTab(2); if (!capture("settings-general.png")) return false;
    m_settings->showTab(3);if(!capture("shortcuts.png"))return false;
    m_settings->showTab(4);if(!capture("system.png"))return false;
    m_settings->showTab(5);if(!capture("diagnostic.png"))return false;
    m_settings->showTab(0); setPage(Onboarding); if (!capture("onboarding.png")) return false;
    setPage(current == Editor ? Library : current);
    return true;
}
}
