#include "replay_engine.h"
#include "core/i18n.h"
#include "history.h"
#include "core/app_log.h"
#include "core/clip_library.h"
#include "core/game_identity.h"
#include "platform/game_detection.h"
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>

namespace clipsapp {
void ReplayEngine::setWindowMode(CaptureWindow mode) {
    if (m_windowMode == mode) return;
    m_windowMode = mode;
    if (m_backend) m_backend->setWindowMode(mode);
    if (m_history) m_history->event("window_change", {{"window", captureWindowName(mode)}});
}
void ReplayEngine::enableHistory(const QString& folder) {
    if (m_history || folder.isEmpty()) return;
    m_history = std::make_unique<History>(folder);
    connect(m_history.get(), &History::tick, this, [this] {
        m_history->sample(stats(), m_backend ? m_backend->pace() : CapturePace{}, replaying(), false, false,
                          m_backend ? m_backend->takeIncidents() : QList<FrameIncident>{});
    });
    connect(this, &ReplayEngine::replayFailed, this, [this] { m_history->event("buffer_error"); });
    connect(this, &ReplayEngine::recordingStarted, this, [this] { m_history->event("recording_start"); });
}
void ReplayEngine::logCompletedExport() {
    if (!std::exchange(m_exportPending,false) || !m_history) return;
    const auto result = m_export.result();
    if (result.error.isEmpty()) m_history->file("replay_mp4", result.path, result.seconds);
    else m_history->event("replay_save_error");
}
ReplayEngine::ReplayEngine(QObject* parent, CaptureBackendFactory factory) : QObject(parent), m_factory(std::move(factory)) {
    if (appLog()) enableHistory(QDir(appLog()->directory()).filePath("performance"));
    m_timer.setInterval(500); connect(&m_timer, &QTimer::timeout, this, [this] {
        if (m_state == State::Running) followGame(false);
        // A replay whose buffer on disk could not be set up keeps nothing: it is said, and the recording goes on.
        if (m_keepReplay && m_state == State::Running) if (const auto error = stats().bufferError; !error.isEmpty()) {
            qWarning(qUtf8Printable(trText("Replay : %s")), qUtf8Printable(error)); m_keepReplay = false;
            if (!recording()) stop();
            emit replayFailed(error);
        }
        collectRecording(); emit changed();
    });
    connect(&m_capture, &QFutureWatcher<QString>::finished, this, [this] {
        const auto error = m_capture.result(); m_timer.stop();
        if (error.isEmpty()) qInfo("%s", qUtf8Printable(trText("Replay : arrêté."))); else qWarning(qUtf8Printable(trText("Replay : arrêté sur une erreur : %s")), qUtf8Printable(error));
        // A recording ends with the capture: its file was completed before the capture finished.
        m_recordPending = false; collectRecording(false); m_keepReplay = true;
        // What it measured outlives it: a diagnostic is often copied once the game is closed.
        if (m_backend) if (auto report = m_backend->report(); !report.lines.isEmpty()) { report.lines.prepend(trText("Dernière capture, arrêtée à %1 :").arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")))); m_lastReport = report; }
        if (m_history && m_backend) m_history->sample(stats(), m_backend->pace(), false, true, !error.isEmpty(), m_backend->takeIncidents());
        m_backend.reset();
        setState(error.isEmpty() ? State::Idle : State::Error);
        if (!error.isEmpty()) emit failed(error);
    });
    connect(&m_export, &QFutureWatcher<ExportResult>::finished, this, [this] {
        const auto result = m_export.result(); logCompletedExport(); emit changed();
        if (result.error.isEmpty()) qInfo(qUtf8Printable(trText("Replay : clip de %.1f s sauvegardé dans %s.")), result.seconds, qUtf8Printable(result.path)); else qWarning(qUtf8Printable(trText("Replay : sauvegarde impossible : %s")), qUtf8Printable(result.error));
        if (result.error.isEmpty()) emit saved(result.path, result.seconds); else emit failed(result.error);
    });
}
ReplayEngine::~ReplayEngine() {
    m_stop = true; m_capture.waitForFinished(); m_export.waitForFinished();
    logCompletedExport();
    if (m_backend && m_history) {
        const auto result = m_backend->takeRecording();
        if (result.kept) m_history->file("recording_mp4", result.path, result.seconds, result.frames, !result.error.isEmpty());
        m_history->sample(stats(), m_backend->pace(), false, true, !m_capture.result().isEmpty(), m_backend->takeIncidents());
    }
}
bool ReplayEngine::supported() {
#ifdef Q_OS_WIN
    return true;
#else
    return false;
#endif
}
void ReplayEngine::setState(State state) { m_state = state; emit changed(); }
CaptureStats ReplayEngine::stats() const { return m_backend ? m_backend->stats() : CaptureStats{}; }
CaptureReport ReplayEngine::report() const {
    if (m_backend) if (auto report = m_backend->report(); !report.lines.isEmpty()) { report.lines.prepend(trText("Capture en cours :")); return report; }
    return m_lastReport;
}
bool ReplayEngine::start(const RecordingProfile& profile, const QString& directory, QString& error, Purpose purpose) {
    if (!supported()) { error = trText("La capture Linux sera ajoutée avec PipeWire et le portail KDE."); return false; }
    if (m_state == State::Starting || m_state == State::Running || m_state == State::Stopping || m_capture.isRunning() || m_export.isRunning()) { error = trText("Une capture ou une sauvegarde est encore en cours."); return false; }
    if (profile.video.targetId.isEmpty()) { error = trText("Choisissez un écran ou une fenêtre dans la configuration."); return false; }
    for (const auto& source : profile.sources)
        if (source.enabled && source.targetId.isEmpty()) { error = trText("Choisissez une cible pour la source audio : ") + source.name; return false; }
    if (!QDir::isAbsolutePath(directory) || !QDir().mkpath(directory)) { error = trText("Impossible de créer le dossier des clips."); return false; }
    m_directory = directory; m_profileName = profile.name; m_stop = false;
    m_gameName = profile.gameName.trimmed(); m_detectGame = profile.detectGame && m_gameName.isEmpty(); m_videoTarget = profile.video.targetId;
    m_gameExecutable.clear(); followGame(true);
    m_backend = m_factory(profile);
    if (!m_backend) { error = trText("Moteur de capture indisponible sur ce système."); return false; }
    m_backend->setWindowMode(m_windowMode);
    const auto& video = profile.video; QStringList sources; for (const auto& source : profile.sources) if (source.enabled) sources.append(QStringLiteral("%1 (%2)").arg(source.name, sourceKindKey(source.kind)));
    const bool onDisk = profile.replay.storage == QLatin1String("disk");
    const auto storage = onDisk ? trText("sur disque (%1)").arg(QDir::toNativeSeparators(replayDiskFolder(profile.replay))) : trText("en mémoire");
    qInfo(qUtf8Printable(trText("Replay : démarrage du profil « %s » sur %s, %dx%d à %d FPS, %s, effort %s, %s %d, encodeur %s, %d s gardées %s, plafond %d Mio. Sources : %s.")), qUtf8Printable(profile.name), qUtf8Printable(video.targetId.section('|', 0, 0)), video.width, video.height, video.fps,
        qUtf8Printable(video.codec), qUtf8Printable(video.effort), qUtf8Printable(video.rateControl), video.rateControl == QLatin1String("quality") ? video.quality : video.bitrateMbps, qUtf8Printable(video.encoder), profile.replay.durationSeconds, qUtf8Printable(storage),
        onDisk ? profile.replay.diskLimitMiB : profile.replay.memoryLimitMiB, qUtf8Printable(sources.join(QStringLiteral(", "))));
    // A capture for a recording alone keeps no replay: nothing fills the memory or the disk for it.
    m_keepReplay = purpose == Purpose::Replay; m_recordPending = purpose == Purpose::Recording; m_backend->setBuffering(m_keepReplay);
    if (!m_keepReplay) qInfo("%s", qUtf8Printable(trText("Replay : capture pour un enregistrement seul, sans replay.")));
    if (m_history) m_history->begin(profile, m_keepReplay, m_windowMode);
    setState(State::Starting); m_timer.start();
    const auto backend = m_backend;
    m_capture.setFuture(QtConcurrent::run([this, backend] {
        return backend->run(m_stop, [this](QString encoder) {
            qInfo(qUtf8Printable(trText("Replay : actif, encodeur %s.")), qUtf8Printable(encoder));
            QMetaObject::invokeMethod(this, [this,encoder] {
                if (m_state != State::Starting) return;
                if (m_history) m_history->event("capture_ready", {{"encoder",encoder}});
                setState(State::Running);
                if (!std::exchange(m_recordPending, false)) return;
                QString error; if (startRecording(error)) return;
                emit recordingFailed(error); if (!m_keepReplay) stop();
            }, Qt::QueuedConnection);
        });
    }));
    return true;
}
void ReplayEngine::stop() {
    if (m_state == State::Starting || m_state == State::Running) { m_stop = true; setState(State::Stopping); }
}
void ReplayEngine::stopReplay() {
    if (!recording()) { stop(); return; }
    // The recording goes on: the replay lets go of its seconds and their memory.
    if (m_keepReplay) { m_keepReplay = false; if (m_backend) m_backend->setBuffering(false); qInfo("%s", qUtf8Printable(trText("Replay : arrêté, l'enregistrement continue."))); }
    emit changed();
}
void ReplayEngine::startReplay() {
    if ((m_state != State::Starting && m_state != State::Running) || m_keepReplay) return;
    m_keepReplay = true; if (m_backend) m_backend->setBuffering(true); qInfo("%s", qUtf8Printable(trText("Replay : démarré pendant l'enregistrement.")));
    emit changed();
}
bool ReplayEngine::save(QString& error) {
    if (m_state != State::Running || !m_keepReplay) { error = trText("Activez le replay avant de sauvegarder un clip."); return false; }
    if (m_export.isRunning()) { error = trText("Un clip est déjà en cours de sauvegarde."); return false; }
    if (!m_backend || stats().seconds <= 0) { error = trText("Le buffer attend encore sa première image clé. Réessayez dans quelques secondes."); return false; }
    QString folder; const auto destination = gameDirectory(folder, error); if (destination.isEmpty()) return false;
    const auto filename = QString("%1-%2-%3.mp4").arg(folder, QDateTime::currentDateTime().toString("yyyy-MM-dd_HH-mm-ss-zzz"), QUuid::createUuid().toString(QUuid::Id128).left(8));
    const auto path = QDir(destination).filePath(filename);
    const auto task = m_backend->prepareSave(path);
    m_exportPending = true;
    m_export.setFuture(QtConcurrent::run(task)); emit changed(); return true;
}
void ReplayEngine::setDirectory(const QString& directory) {
    if (!QDir::isAbsolutePath(directory) || directory == m_directory) return;
    m_directory = directory; qInfo(qUtf8Printable(trText("Replay : les prochains clips iront dans %s.")), qUtf8Printable(QDir::toNativeSeparators(directory)));
}
void ReplayEngine::followGame(bool now) {
    if (!m_detectGame) return;
    QString executable, why; const auto name = detectCapturedGame(m_videoTarget, &executable, &why);
    if (!name.isEmpty()) {
        // Said once per game: what was taken for one, and on what proof. A clip filed under a wrong name is explained there.
        if (name != m_gameName || executable != m_gameExecutable) {
            qInfo(qUtf8Printable(trText("Jeu : « %s » reconnu, %s (%s).")), qUtf8Printable(name), qUtf8Printable(why), qUtf8Printable(QFileInfo(executable).fileName()));
            m_gameName = name; m_gameExecutable = executable;
            emit gameRecognized(name,executable);
        }
        return;
    }
    // Behind another window the game keeps its name; closed, the clips go back to the profile's.
    // Its process is looked for every two seconds, and always before a clip is named.
    const auto time = QDateTime::currentMSecsSinceEpoch();
    if (m_gameExecutable.isEmpty() || (!now && time - m_gameCheckedAt < 2000)) return;
    m_gameCheckedAt = time;
    if (runningPrograms({m_gameExecutable}).isEmpty()) { qInfo(qUtf8Printable(trText("Jeu : « %s » est fermé, les clips reprennent le nom du profil.")), qUtf8Printable(m_gameName)); m_gameName.clear(); m_gameExecutable.clear(); }
}
QString ReplayEngine::gameDirectory(QString& folder, QString& error) {
    followGame(true);
    // The folder the game already has, whatever spelling made it, rather than a second one beside it.
    const auto destination = categoryFolder(m_directory, m_gameName.isEmpty() ? m_profileName : m_gameName); folder = QFileInfo(destination).fileName();
    if (!QDir().mkpath(destination)) { error = trText("Impossible de créer le sous-dossier des clips."); return {}; }
    return destination;
}
bool ReplayEngine::startRecording(QString& error) {
    if (m_state != State::Running || !m_backend) { error = trText("Le replay n'est pas actif."); return false; }
    if (stats().recording) { error = trText("Un enregistrement est déjà en cours."); return false; }
    QString folder; const auto destination = gameDirectory(folder, error); if (destination.isEmpty()) return false;
    const auto filename = trText("%1-Enregistrement-%2-%3.mp4").arg(folder, QDateTime::currentDateTime().toString("yyyy-MM-dd_HH-mm-ss-zzz"), QUuid::createUuid().toString(QUuid::Id128).left(8));
    const auto path = QDir(destination).filePath(filename);
    error = m_backend->startRecording(path);
    if (m_history && !error.isEmpty()) m_history->event("recording_start_error");
    if (!error.isEmpty()) { qWarning(qUtf8Printable(trText("Enregistrement : non démarré : %s")), qUtf8Printable(error)); return false; }
    qInfo(qUtf8Printable(trText("Enregistrement : démarré dans %s.")), qUtf8Printable(path));
    emit recordingStarted(path); emit changed(); return true;
}
void ReplayEngine::recordWhenRunning() {
    if (m_state != State::Starting) return;
    m_recordPending = true; emit changed();
}
void ReplayEngine::stopRecording() {
    if (std::exchange(m_recordPending, false)) { if (!m_keepReplay) stop(); emit changed(); return; }
    if (m_backend) m_backend->stopRecording();
    emit changed();
}
void ReplayEngine::collectRecording(bool stopWithIt) {
    if (!m_backend) return;
    const auto result = m_backend->takeRecording(); if (result.path.isEmpty()) return;
    if (m_history) {
        if (result.kept) m_history->file("recording_mp4", result.path, result.seconds, result.frames, !result.error.isEmpty());
        else m_history->event("recording_error");
    }
    if (result.kept) qInfo(qUtf8Printable(trText("Enregistrement : %.1f s gardées dans %s%s.")), result.seconds, qUtf8Printable(result.path), qUtf8Printable(result.error.isEmpty() ? QString() : QStringLiteral(" (") + result.error + ')'));
    else qWarning(qUtf8Printable(trText("Enregistrement : rien de gardé : %s")), qUtf8Printable(result.error));
    emit recorded(result.path, result.seconds, result.kept, result.error);
    // Without a replay, the capture ends with the recording.
    if (stopWithIt && !m_keepReplay) stop();
}
#ifndef Q_OS_WIN
std::shared_ptr<CaptureBackend> createCaptureBackend(const RecordingProfile&) { return {}; }
#endif
}
