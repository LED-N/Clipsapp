#include "studio.h"
#include "core/i18n.h"
#include "update_exit.h"
#include "markup.h"
#include "core/variant.h"
#include "platform/install.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QQuickItem>
#include <utility>

namespace clipsapp::quick {
using State=UpdateService::State;
void Studio::setupDistribution() {
    if (m_isolated || QCoreApplication::arguments().contains("--data-dir") ||
        QDir(m_directory)!=QDir(defaultConfigDirectory())) return;
    const auto root=QCoreApplication::applicationDirPath();
    const auto paths=install::currentUser();
    m_managed=paths.sameRoot(root) && paths.registered();
    m_portable=!paths.sameRoot(root) && !paths.registered() && publishedCopy(root) &&
        QFileInfo(QDir(root).filePath(InstallPackage::catalogue())).isFile();
    emit distributionChanged();
}
QVariantMap Studio::distribution() const {
    const bool online=m_updates && m_updates->enabled();
    const auto state=online?m_updates->state():State::Idle;
    QString status="idle";
    switch (state) {
        case State::Idle: break;
        case State::Checking: status="checking"; break;
        case State::Available: status="available"; break;
        case State::Downloading: status="downloading"; break;
        case State::Unpacking: status="unpacking"; break;
        case State::Ready: status="ready"; break;
        case State::Failed: status="failed"; break;
    }
    const auto error=state==State::Failed?m_updates->error():m_updateError;
    return {{"installed",m_managed},{"portable",m_portable},{"online",online},{"phase",status},
            {"error",error},{"checked",m_hasChecked},{"automatic",m_saved.updateMode()=="auto" && m_managed},
            {"progress",online?m_updates->progress():0.},{"bytes",online?m_updates->info().bytes:0},
            {"target",online?m_updates->info().version.toString():QString()},{"waiting",m_autoDownload},
            {"installPending",m_installPending},{"busy",online && m_updates->busy()}};
}
void Studio::followUpdates(const QString& repository) {
    // Isolated runs and builds without a release channel never poll GitHub.
    if (m_updates || m_isolated || repository.isEmpty()) return;
    m_updates=new UpdateService(version(),QCoreApplication::applicationDirPath(),this);
    m_updates->setRepository(repository);
    bindUpdates();
}
bool Studio::followTestFeed(const QString& root,const QUrl& feed) {
    if (!m_isolated || m_updates || !feed.isLocalFile()) return false;
    const auto places=install::testLocations(root);
    if (!places || !places->registered() || !containsPath(places->testRoot,feed.toLocalFile()) ||
        !plainPath(feed.toLocalFile()) || !QFileInfo(places->program()).isFile()) return false;
    m_managed=true;
    const auto previous=places->previousVersion();
    m_updates=new UpdateService(previous.isEmpty()?version():previous,places->root,this);
    m_updates->setFeed(feed);
    bindUpdates();
    return true;
}
bool Studio::saveUpdateMode(const QString& value) {
    if (m_firstLaunch || !m_error.isEmpty() || !QStringList{"manual","notify","auto"}.contains(value)) return false;
    auto saved=m_saved;
    saved.setUpdateMode(value);
    QString error;
    if (!m_store.save(saved,error)) { toast(trText("Préférence non enregistrée"),error,"warn"); return false; }
    m_saved=saved;
    m_config.setUpdateMode(value);
    syncConfig();
    updatePolicyChanged();
    return true;
}
void Studio::updatePolicyChanged() {
    m_autoDownload=false;
    m_updateDelay.stop();
    if (m_updates && m_updates->enabled()) {
        if (!m_saved.checkUpdates && m_updates->busy()) m_updates->cancel();
        else if (m_saved.checkUpdates && m_updates->state()==State::Idle) m_updates->check();
        if (m_saved.updateMode()=="auto" && m_managed && m_updates->state()==State::Available) {
            m_autoDownload=true; m_updateDelay.start();
        }
    }
    emit distributionChanged();
}
bool Studio::canRestart() const {
    const auto* pen=rootObject()?rootObject()->findChild<PenLayer*>("annotations"):nullptr;
    const auto state=m_replay.state();
    return !m_firstLaunch && !m_stopping && !m_quitting && !dirty() && !m_filesBusy && !m_draggingFiles &&
        !pendingTrash() && !m_replay.recording() &&
        !m_work->running() && !m_work->replacing() && !m_keyEditing && !m_region && !m_shotPending &&
        (state==ReplayEngine::State::Idle || state==ReplayEngine::State::Error) && !m_replay.exporting() &&
        !m_deck->playing() && !m_deck->editing()["reducing"].toBool() &&
        !(pen && (pen->saving() || pen->changedImage()));
}
void Studio::resumeRequestedUpdate() {
    if (!m_installPending || m_isolated || m_quitting || m_stopping ||
        !m_updates || m_updates->state()!=State::Ready) return;
    if (!canRestart()) {
        // Only while a user-requested update is ready. Some blockers, such
        // as a screen region being drawn, have no dedicated completion signal.
        m_restartDelay.start(1000);
        return;
    }
    m_installPending=false;
    m_manualInstall=true;
    quit();
}
void Studio::bindUpdates() {
    if (!m_updates->enabled()) return;
    m_restartDelay.setSingleShot(true);
    connect(&m_restartDelay,&QTimer::timeout,this,&Studio::resumeRequestedUpdate);
    m_updateDelay.setSingleShot(true);
    m_updateDelay.setInterval(1700);
    // When busy, wait for a state change. No polling and no download while
    // starting/stopping a replay or encoding a clip.
    const auto resume=[this] {
        if (m_autoDownload && !m_updateDelay.isActive() && canRestart()) m_updateDelay.start();
    };
    connect(this,&Studio::filesChanged,this,resume);
    connect(this,&Studio::captureChanged,this,resume);
    connect(this,&Studio::configChanged,this,resume);
    connect(m_work,&Work::changed,this,resume);
    connect(m_deck,&Playback::statusChanged,this,resume);
    connect(m_deck,&Playback::editChanged,this,resume);
    connect(&m_updateDelay,&QTimer::timeout,this,[this] {
        if (!m_autoDownload || !m_managed || m_saved.updateMode()!="auto" ||
            m_updates->state()!=State::Available || !canRestart()) return;
        m_autoDownload=false;
        m_updates->download();
    });
    connect(m_updates,&UpdateService::available,this,[this](bool) {
        if (m_updates->state()!=State::Available) return;
        if (m_managed && m_saved.updateMode()=="auto") {
            m_autoDownload=true;
            m_updateDelay.start();
            emit distributionChanged();
        } else {
            toast(trText("Mise à jour disponible"),trText("La version ")+m_updates->info().version.toString()+trText(" est disponible."),"refresh",trText("Mettre à jour"),
                [this]{
                    if (m_updates->state()!=State::Available) return;
                    emit updateProgressRequested();
                    updateAction();
                });
        }
    });
    connect(m_updates,&UpdateService::upToDate,this,[this](bool manual) {
        m_hasChecked=true; m_updateError.clear(); emit distributionChanged();
        if (manual) toast(trText("Clipsapp est à jour"),{},"ok");
    });
    connect(m_updates,&UpdateService::checkFailed,this,[this](const QString& error,bool manual) {
        m_updateError=error; emit distributionChanged();
        if (manual) toast(trText("Vérification indisponible"),error,"warn");
    });
    connect(m_updates,&UpdateService::changed,this,[this] {
        const auto state=m_updates->state();
        if (state==State::Checking || state==State::Downloading) m_updateError.clear();
        if (state==State::Failed || state==State::Available || state==State::Idle) m_installPending=false;
        emit distributionChanged();
        if (m_quitting || m_stopping) return;
        if (state==State::Ready) {
            if (m_installPending) {
                if (!canRestart())
                    toast(trText("Mise à jour en attente"),trText("Arrêtez la lecture ou la capture, terminez les opérations et enregistrez vos réglages."),"clock");
                m_restartDelay.start(450);
            } else if (m_managed && m_saved.updateMode()=="auto")
                toast(trText("Mise à jour prête"),trText("Installation prévue quand vous quitterez l’application."),"ok");
            else toast(trText("Mise à jour prête"),trText("Le journal s’ouvrira au redémarrage."),"ok",trText("Installer"),
                [this]{ if (m_updates->state()==State::Ready) updateAction(); });
        } else if (state==State::Failed) toast(trText("Mise à jour impossible"),m_updates->error(),"warn");
    });
    emit distributionChanged();
    if (m_saved.checkUpdates && !m_firstLaunch)
        QTimer::singleShot(4000,m_updates,[this]{
            if (!m_stopping && m_saved.checkUpdates && !m_hasChecked && m_updates->state()==State::Idle)
                m_updates->check();
        });
}
void Studio::updateAction() {
    if (!m_updates || !m_updates->enabled() || m_stopping) return;
    m_autoDownload=false;
    m_updateDelay.stop();
    m_restartDelay.stop();
    if (m_updates->busy()) { m_installPending=false; m_updates->cancel(); return; }
    if (m_updates->state()==State::Available) {
        m_installPending=true;
        m_updates->download();
        return;
    }
    if (m_updates->state()!=State::Ready) { m_updates->check(true); return; }
    m_installPending=!m_installPending;
    emit distributionChanged();
    if (m_installPending) resumeRequestedUpdate();
}
void Studio::installPortable() {
    if (!m_portable || m_isolated || !canRestart() || (m_updates && m_updates->state()!=State::Idle &&
        m_updates->state()!=State::Available && m_updates->state()!=State::Failed)) {
        toast(trText("Installation en attente"),trText("Terminez les opérations et enregistrez vos réglages avant d’ouvrir l’assistant."),"warn");
        return;
    }
    m_migrateOnExit=true;
    quit();
}
void Studio::finishUpdate() {
    if (m_isolated || !m_updates || m_migrateOnExit) return;
    m_updateDelay.stop();
    if (!m_manualInstall) {
        if (!m_managed || m_saved.updateMode()!="auto") return;
        hide();
        if (!awaitAutomaticUpdate(*this,std::exchange(m_autoDownload,false))) return;
    }
    if (m_updates->state()!=State::Ready) return;
    // We get here only on a full exit, after the last file has closed.
    // Re-check the files off screen. Automatic installation never reopens
    // the application on top of a game.
    hide();
    QString error;
    m_relaunch=m_manualInstall;
    m_installFailed=!m_updates->install(error);
    if (m_installFailed) qWarning().noquote()<<trText("Mise à jour annulée.")<<error;
}
}
