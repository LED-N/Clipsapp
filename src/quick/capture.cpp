#include "studio.h"
#include "core/i18n.h"
#include "ui/clip_feedback.h"
#include "capture/history.h"
#include "platform/windows_monitors.h"
#include <QDir>
#include <QFileInfo>

namespace clipsapp::quick {
using State = ReplayEngine::State;
using Purpose = ReplayEngine::Purpose;
void Studio::setupReplay() {
    connect(&m_saveKey,&GlobalHotkey::activated,this,&Studio::saveReplay);
    connect(&m_replay,&ReplayEngine::gameRecognized,this,&Studio::rememberGameLogo);
    connect(&m_replay,&ReplayEngine::changed,this,&Studio::updateCapture);
    connect(&m_replay,&ReplayEngine::failed,this,[this](const QString& error) {
        if (m_replay.state()==State::Error) { m_replayError=error; m_auto.failed(); updateCapture(); }
        toast(trText("Capture interrompue"),error,"warn",trText("Réglages"),[this]{emit navigate(6,0);});
    });
    connect(&m_replay,&ReplayEngine::replayFailed,this,[this](const QString& error){
        toast(trText("Replay indisponible"),error,"warn",trText("Réglages"),[this]{emit navigate(6,0);});
        updateCapture();
    });
    connect(&m_replay,&ReplayEngine::recordingFailed,this,[this](const QString& error){
        toast(trText("Échec de l’enregistrement"),error,"warn");
    });
    connect(&m_replay,&ReplayEngine::recordingStarted,this,[this](const QString& path){
        m_writing=QDir::cleanPath(path); m_recordAt=QDateTime::currentMSecsSinceEpoch(); m_stopAt=0;
        if (m_saved.recordSound) playClipSavedSound(m_saved.recordSoundId,m_saved.recordSoundVolume);
        if (m_saved.clipSavedNotification) message(trText("Enregistrement démarré"),QFileInfo(path).completeBaseName(),"rec");
    });
    connect(&m_replay,&ReplayEngine::recorded,this,[this](const QString& path,double seconds,bool kept,const QString& error) {
        m_writing.clear();
        if (!kept) { toast(trText("Enregistrement non conservé"),error,"warn"); return; }
        const qint64 ms=qRound64(seconds*1000), end=m_stopAt>m_recordAt?m_stopAt:m_recordAt+ms;
        keepMarks(path,end-ms,end);
        m_index.fresh.insert(path); refresh();
        if (m_saved.stopSound) playClipSavedSound(m_saved.stopSoundId,m_saved.stopSoundVolume);
        if (m_saved.clipSavedNotification || !error.isEmpty())
            message(error.isEmpty()?trText("Enregistrement sauvegardé"):trText("Enregistrement interrompu"),
                  error.isEmpty()?QFileInfo(path).completeBaseName():error,error.isEmpty()?"ok":"warn",trText("Dossier"),[this,path]{reveal(path);});
    });
    connect(&m_replay,&ReplayEngine::saved,this,[this](const QString& path,double seconds) {
        keepMarks(path,m_saveAt-qRound64(seconds*1000),m_saveAt);
        m_index.fresh.insert(path); emit replaySaved(); refresh();
        if (m_saved.clipSavedSound) playClipSavedSound(m_saved.clipSavedSoundId,m_saved.clipSavedSoundVolume);
        if (m_saved.clipSavedNotification) message(trText("Clip sauvegardé"),QFileInfo(path).completeBaseName()+"   ·   "+formatBytes(QFileInfo(path).size()),
            "ok",trText("Afficher"),[this,path]{emit navigate(0,0); m_clips.resetFilters(); m_clips.select(path); emit m_clips.reveal(m_clips.rowOf(path));});
    });
    updateCapture();
}
void Studio::keepMarks(const QString& path,qint64 start,qint64 end) {
    for (auto time : std::as_const(m_markTimes)) if (time>=start && time<=end && m_index.marks.value(path).size()<200)
        m_index.marks[path][time-start]=QString();
    if (m_index.marks.contains(path) && !m_index.saveMarks()) toast(trText("Signets non enregistrés"),trText("Vérifiez le disque."),"warn");
}
void Studio::updateCapture() {
    const auto stats=m_replay.stats();
    const auto state=m_replay.state();
    const auto& p=*m_saved.activeProfile();
    const bool running=m_replay.replaying(), recording=m_replay.recording();
    const bool busy=state==State::Starting || state==State::Running || state==State::Stopping;
    if (!running) m_saveKey.unbind();
    if (m_restart && state==State::Idle && !m_stopping) {
        m_restart=false;
        QTimer::singleShot(0,this,[this]{ start(Purpose::Replay); });
    }
    if (stats.screenLost && !m_screenLost)
        toast(trText("Source indisponible"),trText("La fenêtre à capturer a disparu."),"warn",trText("Écran principal"),[this]{captureWhole();});
    m_screenLost=stats.screenLost;
    if (m_work) {
        const auto* history=m_replay.history();
        if (busy && ((history && history->encoderBusy()) || stats.lost>.02)) m_work->captureBusy(true);
        else if (!busy || stats.lost<.005) m_work->captureBusy(false);
    }
    refreshTray();
    if (m_prefs && m_armed) {
        m_prefs->controller().setBindings(m_saved,running,true);
    }
    if (!m_isolated && m_tray && (!isVisible() || visibility()==QWindow::Minimized)) return;
    // The encoder retains whole GOPs. Only the displayed duration is
    // capped, keeping the complete keyframe available for the saved clip.
    const qint64 capacity=p.replay.durationSeconds*1000ll;
    const auto elapsed=running?std::clamp<qint64>(qRound64(stats.seconds*1000),0,capacity):0;
    QVariantMap view{{"active",running},{"busy",busy},{"recording",recording},{"starting",state==State::Starting},{"stopping",state==State::Stopping},
        {"elapsed",durationText(elapsed)},{"capacity",durationText(capacity)},
        {"recordClock",durationText(qRound64(stats.recordingSeconds*1000))},{"warning",m_replayError.isEmpty()?stats.warning:m_replayError},
        {"replayKey",p.replay.hotkey},{"recordKey",m_saved.recordHotkey},{"saving",m_replay.exporting()},
        {"canSave",running && state==State::Running && !m_replay.exporting() && stats.seconds>0},
        {"bytes",stats.bytes},{"lost",stats.lost},{"fps",stats.effectiveFps},{"encoder",stats.encoder},{"status",int(state)}};
    if (view!=m_capture) { m_capture=std::move(view); emit captureChanged(); }
}
bool Studio::start(Purpose purpose,bool automatic) {
    if (m_stopping || !m_canCapture || m_firstLaunch || !ReplayEngine::supported() || m_replay.state()==State::Stopping) return false;
    if (dirty() && (automatic || !saveConfig(false))) return false;
    QString error;
    auto p=*m_saved.activeProfile();
    // Keep the user's last category in the profile when switching back to
    // automatic filing, without overriding recognition in the replay engine.
    if (p.detectGame) p.gameName.clear();
#ifdef Q_OS_WIN
    if (automatic && !p.video.targetId.startsWith("screen:")) {
        bool found=false;
        for (const auto& monitor:windowsMonitors()) if (monitor.primary) {
            found=true; p.video.targetId=monitorTargetId(monitor); p.video.targetLabel=monitorLabel(monitor); break;
        }
        if (!found) return false;
    }
#endif
    if (!m_isolated && purpose==Purpose::Replay) {
        const bool ok=m_saveKey.bind(QKeySequence::fromString(p.replay.hotkey,QKeySequence::PortableText),error);
        m_prefs->setKeyConflict(Preferences::ReplayKey,ok?QString():p.replay.hotkey);
        if (!ok) {
            toast(trText("Raccourci de replay indisponible"),p.replay.hotkey+"   ·   "+error,"warn",trText("Raccourcis"),[this]{emit navigate(6,2);});
            return false;
        }
    }
    m_replayError.clear();
    if (purpose==Purpose::Replay && (m_replay.state()==State::Running || m_replay.state()==State::Starting)) {
        m_replay.startReplay();
    } else if (!m_replay.start(p,m_saved.libraryPath,error,purpose)) {
        m_saveKey.unbind();
        toast(trText("Capture indisponible"),error,"warn",trText("Réglages"),[this]{emit navigate(6,0);});
        return false;
    } else m_replayOnDisk=p.replay.storage=="disk";
    if (purpose==Purpose::Replay) m_auto.started(automatic);
    updateCapture();
    return true;
}
void Studio::toggleReplay() {
    if (m_replay.replaying()) { m_restart=false; m_auto.stoppedByUser(); m_replay.stopReplay(); updateCapture(); }
    else start(Purpose::Replay);
}
void Studio::saveReplay() {
    if (!m_replay.replaying() || m_replay.exporting()) return;
    m_saveAt=QDateTime::currentMSecsSinceEpoch();
    QString error;
    if (!m_replay.save(error)) toast(trText("Rien à sauvegarder pour l’instant"),error,"warn");
}
void Studio::toggleRecording() {
    if (m_replay.recording()) {
        m_stopAt=QDateTime::currentMSecsSinceEpoch(); m_replay.stopRecording(); updateCapture(); return;
    }
    QString error;
    switch (m_replay.state()) {
    case State::Running:
        if (!m_replay.startRecording(error)) toast(trText("Impossible de démarrer l’enregistrement"),error,"warn");
        break;
    case State::Starting: m_replay.recordWhenRunning(); break;
    case State::Stopping: return;
    default: start(Purpose::Recording); break;
    }
    updateCapture();
}
}
