#include "diagnostic_report.h"
#include "core/i18n.h"
#include "core/app_log.h"
#include "core/diagnostic.h"
#include "core/variant.h"
#include "platform/system_info.h"
#include "platform/system_load.h"
#ifdef Q_OS_WIN
#include "platform/windows_monitors.h"
#endif
#include <QDateTime>
#include <QDir>
#include <QStorageInfo>

namespace clipsapp {
QString diagnosticReport(const AppConfig& config,const ReplayEngine& replay,const MachineLoad& load,const QString& error,int* count) {
    const auto& p = *config.activeProfile(); const auto& v = p.video; const auto stats = replay.stats(); const auto capture = replay.report();
    QStringList lines{trText("%1 %2 · diagnostic du %3").arg(appName(), QStringLiteral(CLIPSAPP_VERSION), QDateTime::currentDateTime().toString(trText("dd/MM/yyyy à HH:mm"))), systemDescription(), mediaLibraries()};
    lines << machineDescription();
    for (const auto& adapter : graphicsAdapters()) lines << trText("Carte graphique : ") + adapter;
    // The machine first, then what stands out, then the capture and the journal.
    DiagnosticFacts facts; facts.clipWidth = v.width; facts.clipHeight = v.height; facts.clipFps = v.fps; facts.screenTarget = v.targetId.startsWith(QLatin1String("screen:"));
    void* captured = nullptr;
#ifdef Q_OS_WIN
    if (facts.screenTarget) if (const auto screens = captureCandidates(v.targetId, windowsMonitors()); !screens.isEmpty()) captured = screens.first().handle;
#endif
    for (const auto& screen : screenFacts()) {
        const bool shown = captured && screen.handle == captured;
        if (shown) { facts.screenWidth = screen.width; facts.screenHeight = screen.height; facts.screenHertz = screen.hertz; facts.screenHdr = screen.hdr; facts.screenAdapter = screen.adapter; }
        QStringList parts{screen.name, trText("%1 × %2 à %3 Hz").arg(screen.width).arg(screen.height).arg(screen.hertz)};
        if (screen.primary) parts << trText("principal");
        if (screen.hdr) parts << QStringLiteral("HDR");
        if (!screen.adapter.isEmpty()) parts << trText("sur ") + screen.adapter;
        if (shown) parts << trText("capturé");
        lines << parts.join(QStringLiteral(" · "));
    }
    facts.recorders = otherRecorders(); lines << trText("Autres enregistreurs ouverts : ") + (facts.recorders.isEmpty() ? trText("aucun de ceux que Clipsapp connaît") : facts.recorders.join(QStringLiteral(", ")));
    if (const auto busy = loadSummary(load); !busy.isEmpty()) lines << trText("Charge du PC à l'instant : %1.").arg(busy);
    const QStorageInfo volume(config.libraryPath); const int spinning = rotationalDrive(config.libraryPath);
    if (volume.isValid()) { facts.freeBytes = volume.bytesAvailable(); lines << trText("Disque des clips : %1%2 Gio libres").arg(spinning == 1 ? trText("disque dur, ") : spinning == 0 ? QStringLiteral("SSD, ") : QString()).arg(QString::number(volume.bytesAvailable() / 1073741824.0, 'f', 1).replace('.', englishUi() ? '.' : ',')); }
    const auto power = powerFacts(); facts.onBattery = power.onBattery; facts.powerSaver = power.saver; facts.load = load;
    facts.captureAdapter = capture.adapter; facts.encoder = capture.encoder.isEmpty() ? stats.encoder : capture.encoder; facts.lostShare = capture.lostShare; facts.verdict = capture.verdict; facts.standIn = stats.standIn; facts.screenLost = stats.screenLost;
    const auto findings = diagnosticFindings(facts);
    lines << QString() << (findings.isEmpty() ? trText("À regarder en premier : rien d'anormal relevé automatiquement.") : trText("À regarder en premier :"));
    for (const auto& finding : findings) lines << QStringLiteral("- ") + finding;
    lines << QString();
    const bool onDisk = p.replay.storage == QLatin1String("disk");
    lines << trText("Profil « %1 » : %2, %3 × %4 à %5 FPS, %6, encodeur %7, %8 %9, effort %10, %11 s gardées %12, plafond %13 Mio")
        .arg(p.name, v.targetId.section('|', 0, 0)).arg(v.width).arg(v.height).arg(v.fps).arg(v.codec, v.encoder, v.rateControl).arg(v.rateControl == QLatin1String("quality") ? v.quality : v.bitrateMbps).arg(v.effort).arg(p.replay.durationSeconds)
        .arg(onDisk ? trText("sur disque") : trText("en mémoire")).arg(onDisk ? p.replay.diskLimitMiB : p.replay.memoryLimitMiB);
    QStringList sources; for (const auto& source : p.sources) sources << QStringLiteral("%1 (%2, %3%4)").arg(source.name, sourceKindKey(source.kind), source.targetId == QLatin1String("@default") ? trText("par défaut") : source.targetLabel.left(60), source.enabled ? QString() : trText(", désactivée"));
    lines << trText("Sources : ") + sources.join(QStringLiteral(", "));
    const QStringList states{trText("arrêté"), trText("en démarrage"), trText("actif"), trText("en arrêt"), trText("en erreur")};
    lines << trText("Replay : %1%2%3").arg(states.value(int(replay.state())), stats.encoder.isEmpty() ? QString() : QStringLiteral(", ") + stats.encoder, error.isEmpty() ? QString() : QStringLiteral(", ") + error);
    if (replay.state() == ReplayEngine::State::Running) lines << trText("Jeu reconnu : %1").arg(replay.clipGameName() == p.name ? trText("aucun, les clips prennent le nom du profil") : replay.clipGameName());
    if (!stats.silent.isEmpty()) lines << trText("Sources audio absentes : ") + stats.silent.join(QStringLiteral(", "));
    lines << capture.lines;
    lines << trText("Démarrage : avec la session %1, replay automatique %2, %3 jeu(x)").arg(config.launchAtLogin ? trText("oui") : trText("non"), config.autoReplay).arg(config.replayGames.size());
    if (auto* log = appLog()) {
        const auto reports = QDir(log->directory()).entryList({QStringLiteral("crash-*.dmp")}, QDir::Files, QDir::Time);
        if (!reports.isEmpty()) lines << trText("Rapports de plantage : ") + reports.join(QStringLiteral(", "));
        lines << QString() << trText("Journal :") << log->tail(200);
    }
    if (count) *count = int(findings.size());
    return withoutHome(lines.join('\n'));
}

}
