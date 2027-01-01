#include "studio.h"
#include "core/i18n.h"
#include "core/game_identity.h"
#include "platform/game_detection.h"
#include "platform/windows_monitors.h"
#include "platform/windows_video.h"
#include "media/clip_reader.h"
#include "ui/image_tools.h"
#include "ui/clip_feedback.h"
#include <QDir>
#include <QGuiApplication>
#include <QClipboard>
#include <QQuickItem>
#include <QKeyEvent>
#include <QSaveFile>
#include <QScreen>
#include <QtConcurrent/QtConcurrentRun>

namespace clipsapp::quick {
namespace {
// Escape belongs to the region window, even while the scene is dragging,
// or before a keyboard focus item exists.
class RegionView final : public QQuickView {
public:
    using QQuickView::QQuickView;
protected:
    void keyPressEvent(QKeyEvent* event) override {
        if (event->key()==Qt::Key_Escape) { event->accept(); close(); return; }
        QQuickView::keyPressEvent(event);
    }
};
QPair<QString,QImage> savePng(const QImage& image, const QString& file) {
    QSaveFile out(file);
    if (image.isNull() || !QDir().mkpath(QFileInfo(file).absolutePath()) || !out.open(QIODevice::WriteOnly)
        || !image.save(&out,"PNG") || !out.commit()) return {QString("!")+trText("Impossible d’enregistrer la capture dans ")+QFileInfo(file).absolutePath(),{}};
    return {file,image};
}
QString fileIn(const QString& folder) {
    return QDir(folder).filePath(capturedFileName(QFileInfo(folder).fileName(),"png"));
}
}
void Studio::setupShots() {
    m_art->frame=[this](const QString& name)->QImage {
        if (name=="frozen") return m_frozen;
        return {};
    };
    if (!m_isolated) connect(this,&Studio::copyScreenshot,this,[](const QImage& pixels) {
        if (auto* clipboard=QGuiApplication::clipboard()) clipboard->setImage(pixels);
    });
    connect(&m_shotTask,&QFutureWatcher<QPair<QString,QImage>>::finished,this,[this] {
        // Consume the result so the future cannot pin a full screen between captures.
        const auto [path,pixels]=m_shotTask.future().takeResult();
        m_shotPending=false;
        if (path.startsWith('!')) { toast(trText("Capture indisponible"),path.mid(1),"warn"); return; }
        if (!QFileInfo::exists(path)) { toast(trText("Image introuvable"),path,"warn"); return; }
        if (m_saved.screenshotToClipboard && !pixels.isNull()) emit copyScreenshot(pixels);
        if (!m_shotLabel.isEmpty()) {
            QString error;
            if (!m_index.labels.setGame(path,m_shotLabel,error)) toast(trText("Classement indisponible"),error,"warn");
        }
        m_index.fresh.insert(path); m_wantedShots={path}; refresh();
        if (m_saved.screenshotSound) playClipSavedSound(m_saved.screenshotSoundId,m_saved.screenshotSoundVolume);
        if (m_saved.clipSavedNotification)
            message(trText("Capture enregistrée"),QDir::toNativeSeparators(path),"camera",trText("Afficher"),[this,path] {
                emit navigate(2,0);
                if (m_shots.item(path)) { m_shots.resetFilters(); m_shots.select(path); emit m_shots.reveal(m_shots.rowOf(path)); }
            });
    });
}
void Studio::reloadShot(const QString& path) {
    ++m_index.imageRevisions[path];
    m_index.cache.invalidateImage(ThumbnailCache::keyFor(path));
    if (const auto* item=m_shots.item(path)) {
        m_index.cache.invalidateImage(item->key);
        m_shots.refresh({path});
    }
}
void Studio::saveAnnotation(QObject* pen,const QString& path,const QString& expectedKey,bool clipboard) {
    QPointer<PenLayer> layer=qobject_cast<PenLayer*>(pen);
    if (!layer || layer->saving() || m_annotationTask || m_stopping || m_quitting || (!clipboard && !layer->changedImage())) return;
    const auto* item=m_shots.item(path);
    if (!item || item->key!=expectedKey || m_pending.contains(path) ||
        !isInside(path,screenshotsDirectory(m_saved.libraryPath))) {
        toast(trText("Capture indisponible"),trText("L’image d’origine a changé sur le disque. Rouvrez la capture avant de l’annoter."),"warn");
        return;
    }
    if (m_filesBusy) { toast(trText("Opération en cours"),trText("Attendez la fin du traitement."),"clock"); return; }
    if (!clipboard) {
        if (m_index.locked.contains(path)) {
            toast(trText("Capture protégée"),trText("Retirez la protection avant de remplacer cette capture."),"lock");
            return;
        }
        m_filesBusy=true;
        m_index.cache.setActive(false);
        emit filesChanged();
    }
    auto* task=new QFutureWatcher<AnnotationResult>(this);
    m_annotationTask=task;
    connect(task,&QFutureWatcher<AnnotationResult>::finished,this,[this,task,layer,path,clipboard]{
        const auto result=task->future().takeResult();
        m_annotationTask=nullptr;
        task->deleteLater();
        const bool saved=!clipboard && result.error.isEmpty();
        if (!clipboard) {
            if (saved) {
                reloadShot(path);
                m_wantedShots={path};
                if (!result.saved.backup.isEmpty()) {
                    m_pendingOriginals.append(result.saved);
                    m_binTimer.start(m_undoRequested?100:5000);
                }
            }
            m_filesBusy=false;
            m_index.cache.setActive(true);
            emit filesChanged();
            refresh();
        }
        if (layer) layer->finishSave(saved);
        if (!result.error.isEmpty()) {
            toast(clipboard?trText("Copie indisponible"):trText("Enregistrement impossible"),result.error,"warn");
        } else if (clipboard) {
            emit copyScreenshot(result.pixels);
            toast(trText("Image copiée"),{},"copy");
        } else if (result.saved.backup.isEmpty()) {
            toast(trText("Capture enregistrée"),trText("L’original a été déplacé dans la corbeille."),"ok");
        }
    });
    task->setFuture(layer->save(path,expectedKey,clipboard,m_saved.permanentDelete,m_trash));
}
void Studio::takeShot(bool wholeScreen) {
#ifdef Q_OS_WIN
    if (m_isolated || m_region || m_shotPending) return;
    const auto& profile=*m_saved.activeProfile();
    QString fallback;
    for (const auto& monitor : windowsMonitors()) if (fallback.isEmpty() || monitor.primary) fallback=monitorTargetId(monitor);
    const auto target=wholeScreen?fallback:profile.video.targetId;
    if (fallback.isEmpty() && target.isEmpty()) { toast(trText("Aucun écran à capturer"),trText("Choisissez une source dans les réglages."),"warn"); return; }
    auto game=profile.detectGame?QString{}:profile.gameName.trimmed();
    if (profile.detectGame) {
        QString executable;
        game=detectCapturedGame(target.isEmpty()?fallback:target,&executable);
        rememberGameLogo(game,executable);
    }
    if (game.isEmpty()) game=profile.name;
    const auto folder=categoryFolder(screenshotsDirectory(m_saved.libraryPath),game);
    m_shotLabel=game; m_shotPending=true;
    m_shotTask.setFuture(QtConcurrent::run([target,fallback,folder,cursor=profile.video.captureCursor] {
        QString error;
        auto frame=target.isEmpty()?QImage():captureScreenImage(target,cursor,error);
        if (frame.isNull() && !fallback.isEmpty() && target!=fallback) frame=captureScreenImage(fallback,cursor,error);
        return frame.isNull()?qMakePair(QString("!")+error,QImage()):savePng(frame,fileIn(folder));
    }));
#else
    Q_UNUSED(wholeScreen)
#endif
}
void Studio::region() {
#ifdef Q_OS_WIN
    if (m_isolated || m_region || m_shotPending) return;
    auto* screen=QGuiApplication::screenAt(QCursor::pos());
    if (!screen) screen=QGuiApplication::primaryScreen();
    auto frame=screen?screen->grabWindow(0).toImage():QImage();
    if (frame.isNull()) { toast(trText("Capture de zone indisponible"),trText("Impossible de lire cet écran."),"warn"); return; }
    const auto& profile=*m_saved.activeProfile();
    auto game=profile.detectGame?QString{}:profile.gameName.trimmed();
    if (profile.detectGame) for (const auto& monitor : windowsMonitors()) {
        if (monitor.device.compare(screen->name(),Qt::CaseInsensitive)) continue;
        QString executable;
        game=detectCapturedGame(monitorTargetId(monitor),&executable);
        rememberGameLogo(game,executable);
        break;
    }
    chooseRegion(std::move(frame),game.isEmpty()?profile.name:game,screen);
#endif
}
QQuickView* Studio::chooseRegion(QImage frame,const QString& game,QScreen* output) {
    if (m_region || m_shotPending || !output || frame.isNull()) return nullptr;
    m_frozen=std::move(frame);
    m_shotLabel=game;
    m_regionFolder=categoryFolder(screenshotsDirectory(m_saved.libraryPath),m_shotLabel);
    auto* overlay=new RegionView(engine(),nullptr);
    m_region=overlay;
    overlay->setFlags(Qt::Tool | Qt::FramelessWindowHint |
                     (m_isolated ? Qt::WindowDoesNotAcceptFocus : Qt::WindowStaysOnTopHint));
    overlay->setScreen(output);
    overlay->setResizeMode(QQuickView::SizeRootObjectToView);
    overlay->setGeometry(m_isolated ? QRect(QPoint(-28000,-28000),m_frozen.deviceIndependentSize().toSize()) : output->geometry());
    overlay->setSource(QUrl("qrc:/Studio/Region.qml"));
    if (!overlay->rootObject()) { delete overlay; m_frozen={}; toast(trText("Capture de zone indisponible")); return nullptr; }
    overlay->rootObject()->setProperty("pixels",m_frozen.size());
    connect(overlay,&QWindow::visibleChanged,this,[this,overlay](bool visible) {
        if (!visible) { if (m_region==overlay) { m_frozen={}; m_region.clear(); } overlay->deleteLater(); }
    });
    connect(qApp,&QGuiApplication::screenRemoved,overlay,[overlay,output](QScreen* removed){ if (removed==output) overlay->close(); });
    overlay->show();
    if (!m_isolated) {
        overlay->raise(); overlay->requestActivate();
        connect(overlay,&QWindow::activeChanged,overlay,[overlay]{
            if (overlay->isVisible() && !overlay->isActive()) overlay->hide();
        });
    }
    return overlay;
}
void Studio::finishRegion(const QRectF& rect) {
    if (!m_region) return;
    const auto native=selectionPixels(rect,m_region->size(),m_frozen.size());
    const auto pixels=native.isEmpty()?QImage():m_frozen.copy(native);
    m_region->close(); m_frozen={};
    if (!pixels.isNull() && !m_shotPending) {
        m_shotPending=true;
        m_shotTask.setFuture(QtConcurrent::run([pixels,folder=m_regionFolder]{return savePng(pixels,fileIn(folder));}));
    }
}
void Studio::still() {
    if (m_shotPending || !m_deck->ready() || m_region) return;
    const auto path=m_deck->path();
    const auto* entry=m_clips.item(path);
    const auto game=entry?entry->game:QString();
    const auto folder=categoryFolder(screenshotsDirectory(m_saved.libraryPath),game.isEmpty()?"Montage":game);
    m_shotLabel=game; m_shotPending=true;
    m_shotTask.setFuture(QtConcurrent::run([path,folder,at=m_deck->position(),crop=m_deck->edit().crop]{
        try {
            std::atomic_bool stop{false};
            ClipReader reader(path,false);
            reader.setFrameOutput({reader.info().size,{},false});
            const auto time=std::clamp<qint64>(at,0,std::max<qint64>(0,reader.info().durationMs-1));
            reader.seek(time); reader.readUntil(time+1,stop,true);
            auto image=reader.frameAt(time);
            if (crop.isValid() && crop!=image.rect()) image=image.copy(crop.intersected(image.rect()));
            return savePng(image,fileIn(folder));
        } catch (const std::exception& e) { return qMakePair(QString("!")+QString::fromUtf8(e.what()),QImage()); }
    }));
}
}
