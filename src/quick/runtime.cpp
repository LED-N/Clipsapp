#include "studio.h"
#include "core/i18n.h"
#include "markup.h"
#include "core/game_identity.h"
#include "core/variant.h"
#include "platform/game_detection.h"
#include "platform/windows_monitors.h"
#include "ui/theme.h"
#include <QApplication>
#include <QCloseEvent>
#include <QCursor>
#include <QDir>
#include <QFileInfo>
#include <QQuickItem>
#include <QScreen>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>

namespace clipsapp::quick {
using State = ReplayEngine::State;
using Purpose = ReplayEngine::Purpose;

void Studio::runtime() {
    m_tray=new QSystemTrayIcon(icon(),this);
    m_trayMenu=std::make_unique<QMenu>();
    auto* menu=m_trayMenu.get();
    menu->setObjectName("tray-menu");
    auto* open=menu->addAction(trText("Ouvrir ")+appName(),this,&Studio::surface);
    menu->addSeparator();
    m_traySave=menu->addAction(trText("Sauvegarder le clip"),this,&Studio::saveReplay);
    auto* zone=menu->addAction(trText("Capturer une zone"),this,[this]{ QTimer::singleShot(180,this,&Studio::region); });
    auto* shot=menu->addAction(trText("Capture d’écran"),this,[this]{QTimer::singleShot(170,this,[this]{takeShot();});});
    m_trayRecord=menu->addAction(trText("Enregistrer"),this,&Studio::toggleRecording);
    m_trayToggle=menu->addAction("Replay",this,&Studio::toggleReplay);
    menu->addSeparator();
    auto* settings=menu->addAction(trText("Réglages"),this,[this]{surface(); emit navigate(6,0);});
    auto* exit=menu->addAction(trText("Quitter ")+appName(),this,&Studio::quit);
    connect(menu,&QMenu::aboutToShow,this,[this,menu,open,zone,shot,settings,exit] {
        menu->setStyleSheet(themed(QStringLiteral(R"(
            QMenu { background: {raised}; color: {text}; border: 1px solid {lineStrong}; padding: 6px; font: 14px "Segoe UI"; }
            QMenu::item { padding: 8px 26px 8px 32px; border-radius: 7px; background: transparent; }
            QMenu::item:selected { background: {selected}; }
            QMenu::item:disabled { color: {textOff}; }
            QMenu::separator { height: 1px; margin: 5px 8px; background: {line}; }
            QMenu::icon { padding-left: 8px; }
        )")));
        open->setText(trText("Ouvrir ")+appName());
        m_traySave->setText(trText("Sauvegarder le clip"));
        zone->setText(trText("Capturer une zone"));
        shot->setText(trText("Capture d’écran"));
        settings->setText(trText("Réglages"));
        exit->setText(trText("Quitter ")+appName());
        open->setIcon(icon());
        m_traySave->setIcon(clipsapp::icon("save",tk::accent));
        zone->setIcon(clipsapp::icon("crop")); shot->setIcon(clipsapp::icon("camera"));
        settings->setIcon(clipsapp::icon("settings")); exit->setIcon(clipsapp::icon("power",tk::danger));
        m_trayRecord->setIcon(clipsapp::icon(m_replay.recording()?"stop":"rec",m_replay.recording()?tk::danger:tk::text2));
        m_trayToggle->setIcon(clipsapp::icon("replay",m_replay.replaying()?tk::accent:tk::text2));
    });
    m_tray->setContextMenu(menu);
    connect(m_tray,&QSystemTrayIcon::activated,this,[this](QSystemTrayIcon::ActivationReason reason){
        if (reason==QSystemTrayIcon::Trigger || reason==QSystemTrayIcon::DoubleClick) surface();
    });
    connect(m_tray,&QSystemTrayIcon::messageClicked,this,&Studio::surface);
    connect(this,&QWindow::visibilityChanged,this,[this]{refreshTray(); updateCapture();});
    m_trayTimeout.setSingleShot(true);
    connect(&m_trayTimeout,&QTimer::timeout,this,&Studio::refreshTray);
    refreshTray();
}
void Studio::refreshTray() {
    if (!m_tray || m_quitting || !QSystemTrayIcon::isSystemTrayAvailable()) return;
    if (m_saved.closeToTray || m_trayTimeout.isActive()) {
        if (!m_tray->isVisible()) m_tray->show();
    } else { m_tray->hide(); return; }
    const auto state=m_replay.state();
    const bool running=m_replay.replaying(), recording=m_replay.recording();
    const bool usable=!m_firstLaunch && state!=State::Stopping && ReplayEngine::supported();
    m_traySave->setEnabled(running && state==State::Running && !m_replay.exporting() && m_replay.stats().seconds>0);
    m_trayRecord->setEnabled(recording || usable);
    m_trayToggle->setEnabled(usable);
    m_trayRecord->setText(recording?trText("Arrêter l’enregistrement"):trText("Démarrer un enregistrement"));
    m_trayToggle->setText(running?trText("Arrêter le replay"):trText("Démarrer le replay"));
    const auto hint=appName()+(recording && running?trText(" · Replay et enregistrement actifs"):
                    recording?trText(" · Enregistrement actif"):running?trText(" · Replay actif"):trText(" · Replay arrêté"));
    if (m_tray->toolTip()!=hint) m_tray->setToolTip(hint);
}
bool Studio::startInTray() {
    if (m_firstLaunch || m_saved.launchVisible || !m_saved.closeToTray || !m_tray || !m_tray->isVisible()) return false;
    m_replay.setWindowMode(CaptureWindow::Tray);
    m_index.cache.setBackground(true);
    return true;
}
void Studio::surface() {
    if (m_isolated || m_quitting) return;
    if (visibility()==QWindow::Minimized) setWindowStates(windowStates() & ~Qt::WindowMinimized);
    show(); raise(); requestActivate();
    updateCapture();
}
void Studio::closeEvent(QCloseEvent* event) {
    if (m_quitting || m_isolated) { event->accept(); return; }
    event->ignore();
    if (m_saved.closeToTray && !m_firstLaunch && m_tray && m_tray->isVisible() && QSystemTrayIcon::isSystemTrayAvailable()) {
        m_deck->pause();
        hide();
        if (!m_saved.trayNoticeShown) {
            message(trText("Clipsapp reste ouvert"),trText("Pour quitter, faites un clic droit sur son icône près de l’horloge."),"logo");
            m_saved.trayNoticeShown=m_config.trayNoticeShown=true;
            persist();
        }
        return;
    }
    quit();
}
void Studio::quit() {
    if (m_isolated || m_quitting || m_stopping || m_draggingFiles) return;
    if (m_region) finishRegion({});
    const auto* pen=rootObject()?rootObject()->findChild<PenLayer*>("annotations"):nullptr;
    if (m_filesBusy || m_shotPending || m_work->replacing() || m_replay.exporting() || (pen && pen->saving())) {
        surface();
        toast(trText("Enregistrement en cours"),trText("Attendez la fin de l’écriture sur le disque."),"clock");
        return;
    }
    cancelSelectionTrash();
    if (dirty() || m_replay.recording() || m_work->running() || (pen && pen->changedImage()) || m_deck->editing()["reducing"].toBool()) {
        surface(); emit quitRequested(m_replay.recording(),m_work->running()); return;
    }
    finishQuit();
}
void Studio::finishQuit() {
    if (m_isolated || m_quitting) return;
    if (!m_stopping) {
        m_stopping=true; m_restart=false; m_armed=false; m_watchGames.stop();
        m_saveKey.unbind(); m_shotKey.unbind(); m_recordKey.unbind(); m_zoneKey.unbind(); m_markKey.unbind();
        m_prefs->controller().setBindings(m_saved,false,false);
        m_deck->pause(); m_deck->flush();
        m_work->cancel();
        m_replay.stop();
    }
    if (m_work->running() || m_replay.exporting() || m_filesBusy || m_shotPending || pendingOriginals() ||
        m_replay.state()==State::Stopping || m_replay.state()==State::Running || m_replay.state()==State::Starting) {
        QTimer::singleShot(55,this,&Studio::finishQuit); return;
    }
    m_quitting=true;
    dismissAlert();
    if (m_tray) m_tray->hide();
    if (!m_firstLaunch) persist();
    finishUpdate();
    QCoreApplication::quit();
}
void Studio::announceCrash(const QString& report) {
    qWarning(qUtf8Printable(trText("Rapport de la session précédente : %s")),qUtf8Printable(QFileInfo(report).fileName()));
    toast(trText("La session précédente s’est interrompue"),trText("Un rapport a été conservé sur ce PC."),"warn",trText("Diagnostic"),[this]{emit navigate(20,0);});
}
void Studio::announceLabSettings() {
    toast(trText("Bienvenue dans Clipsapp Lab"),trText("Les réglages de Clipsapp ont été repris. Les prochains changements resteront propres à Lab."),"logo");
}
void Studio::beginAutoReplay(bool atLogin) {
    if (m_isolated || !m_error.isEmpty() || std::exchange(m_autoReady,true)) return;
    m_auto.setMode(m_saved.autoReplay);
    m_watchGames.setInterval(3000);
    m_watchGames.setTimerType(Qt::VeryCoarseTimer);
    connect(&m_watchGames,&QTimer::timeout,this,&Studio::autoTick,Qt::UniqueConnection);
    connect(&m_gameScan,&QFutureWatcher<QStringList>::finished,this,[this] {
        if (m_stopping || m_firstLaunch || m_saved.autoReplay!="games" || dirty() || m_keyEditing) return;
        const auto active=m_gameScan.result();
        const bool busy=m_replay.replaying() || m_replay.state()==State::Stopping;
        switch (m_auto.tick(!active.isEmpty(),busy,QDateTime::currentMSecsSinceEpoch())) {
        case AutoReplay::Action::Start: autoStart(active.value(0)); break;
        case AutoReplay::Action::Stop: m_replay.stopReplay(); break;
        case AutoReplay::Action::None: break;
        }
    });
    QTimer::singleShot(atLogin?10000:1000,this,[this] {
        if (m_stopping) return;
        if (m_auto.launched()==AutoReplay::Action::Start) autoStart({});
        if (m_saved.autoReplay=="games") { m_watchGames.start(); autoTick(); }
    });
}
void Studio::autoTick() {
    if (m_saved.autoReplay!="games" || m_saved.replayGames.isEmpty() || m_gameScan.isRunning() ||
        m_stopping || m_keyEditing || m_firstLaunch || dirty()) return;
    m_gameScan.setFuture(QtConcurrent::run([games=m_saved.replayGames]{ return runningPrograms(games); }));
}
void Studio::autoStart(const QString& program) {
    if (m_firstLaunch || m_stopping || dirty() || m_keyEditing || m_replay.replaying() ||
        m_replay.state()==State::Stopping || m_replay.exporting()) return;
    if (!start(Purpose::Replay,true)) { m_auto.failed(); return; }
    if (!program.isEmpty() && !isActive() && m_saved.clipSavedNotification) {
        auto game=gameNameFromApplication(program,{});
        if (game.isEmpty()) game=QFileInfo(program).completeBaseName();
        const auto& cfg=m_saved.activeProfile()->replay;
        message(trText("Replay actif pour ")+game,trText("%1   ·   %2 secondes").arg(cfg.hotkey).arg(cfg.durationSeconds),"replay");
    }
}
void Studio::captureWhole() {
#ifdef Q_OS_WIN
    if (m_isolated || m_replay.recording() || m_replay.exporting()) {
        toast(trText("Capture en cours"),trText("Terminez l’enregistrement avant de changer de source."),"clock"); return;
    }
    for (const auto& monitor:windowsMonitors()) if (monitor.primary) {
        const auto old=profile().video;
        profile().video.targetId=monitorTargetId(monitor);
        profile().video.targetLabel=monitorLabel(monitor);
        if (!saveConfig(false)) { profile().video=old; syncConfig(); return; }
        if (m_replay.replaying()) { m_restart=true; m_replay.stop(); }
        return;
    }
    toast(trText("Écran indisponible"),trText("Vérifiez la source de capture dans les réglages."),"warn");
#endif
}
}
