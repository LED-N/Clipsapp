#include "capture_pace.h"
#include "core/i18n.h"
#include <QStringList>
#include <algorithm>
namespace clipsapp {
namespace {
// Follow the selected language when formatting decimal values.
QString ms(qint64 microseconds) { return QString::number(microseconds / 1000.0, 'f', 1).replace('.', englishUi() ? '.' : ','); }
}
QString captureWindowName(CaptureWindow window) {
    switch (window) {
    case CaptureWindow::Visible: return QStringLiteral("visible");
    case CaptureWindow::Minimized: return QStringLiteral("minimized");
    case CaptureWindow::Tray: return QStringLiteral("tray");
    case CaptureWindow::Hidden: return QStringLiteral("hidden");
    default: return QStringLiteral("unknown");
    }
}
void CapturePace::observeWindow(CaptureWindow window, int fps, qint64 wake, qint64 send, int skipped, bool repeat) {
    auto& w = byWindow[int(window)];
    ++w.frames; w.lost += skipped; w.repeated += repeat;
    w.wakeUs += wake; w.sendUs += send;
    if (send > 1000000 / std::max(1, fps)) ++w.slowSends;
}
void CapturePace::observeInput(qint64 arrivals, qint64 age) {
    delivered += arrivals;
    if (!arrivals) ++emptyReads;
    if (arrivals > 1) { ++batchReads; superseded += arrivals - 1; }
    if (age >= 0) { ++ageSamples; ageUs += age; }
}
void CapturePace::add(int fps, qint64 lateUs, qint64 readUs, qint64 encodeUs, qint64 soundUs, int lostNow, bool repeatedImage, qint64 outputUs) {
    const qint64 spent[StageCount]{std::max<qint64>(0, lateUs), std::max<qint64>(0, readUs), std::max<qint64>(0, encodeUs), std::max<qint64>(0, soundUs), std::max<qint64>(0, outputUs)};
    ++images; lost += std::max(0, lostNow); if (repeatedImage) ++repeated;
    qint64 total = 0; int heaviest = 0;
    for (int stage = 0; stage < StageCount; ++stage) {
        sumUs[stage] += spent[stage]; maxUs[stage] = std::max(maxUs[stage], spent[stage]); total += spent[stage];
        if (spent[stage] > spent[heaviest]) heaviest = stage;
    }
    ++histogram[std::min<qint64>(bins - 1, (total + 499) / 500)];
    if (total > 1000000 / std::max(1, fps)) ++over[heaviest];
    if (lostNow > 0) missed[heaviest] += lostNow;
}
qint64 CapturePace::percentileUs(int percentile) const {
    qint64 remaining = (images * std::clamp(percentile, 1, 100) + 99) / 100;
    for (int i = 0; i < bins; ++i) if ((remaining -= histogram[i]) <= 0) return i * 500;
    return (bins - 1) * 500;
}
void CapturePace::merge(const CapturePace& other) {
    for (int i = 0; i < bins; ++i) histogram[i] += other.histogram[i];
    images += other.images; lost += other.lost; repeated += other.repeated;
    delivered += other.delivered; sendUs += other.sendUs; receiveUs += other.receiveUs;
    emptyReads += other.emptyReads; batchReads += other.batchReads; superseded += other.superseded;
    ageSamples += other.ageSamples; ageUs += other.ageUs;
    retries += other.retries; recovered += other.recovered; retryUs += other.retryUs; retryLost += other.retryLost;
    queued += other.queued; queueUs += other.queueUs; queueLate += other.queueLate;
    queueDrops += other.queueDrops; sourceMisses += other.sourceMisses;
    for (int i = 0; i < int(CaptureWindow::Count); ++i) {
        auto& w = byWindow[i]; const auto& from = other.byWindow[i];
        w.frames += from.frames; w.lost += from.lost; w.repeated += from.repeated;
        w.wakeUs += from.wakeUs; w.sendUs += from.sendUs; w.slowSends += from.slowSends;
    }
    for (int i = 0; i < StageCount; ++i) missed[i] += other.missed[i];
    for (int stage = 0; stage < StageCount; ++stage) { sumUs[stage] += other.sumUs[stage]; maxUs[stage] = std::max(maxUs[stage], other.maxUs[stage]); over[stage] += other.over[stage]; }
}
QString paceSummary(const CapturePace& pace) {
    const auto count = std::max<qint64>(1, pace.images);
    const auto stage = [&](CapturePace::Stage which) { return QStringLiteral("%1 / %2 ms").arg(ms(pace.sumUs[which] / count), ms(pace.maxUs[which])); };
    return trText("%1 images, %2 perdues (%3 %), %4 répétées faute d'image nouvelle à l'écran. Par image, en moyenne / au pire : réveil en retard de %5, lecture de l'écran %6, encodage %7, son %8.")
        .arg(pace.images).arg(pace.lost).arg(QString::number(pace.lostShare() * 100, 'f', pace.lost && pace.lostShare() < 0.001 ? 3 : 1).replace('.', englishUi() ? '.' : ',')).arg(pace.repeated)
        .arg(stage(CapturePace::Wake), stage(CapturePace::Read), stage(CapturePace::Encode), stage(CapturePace::Sound))
        + trText(" Paquets et files %1. Temps total p95 / p99 (plafond 64 ms) : %2 / %3 ms.")
            .arg(stage(CapturePace::Output), ms(pace.percentileUs(95)), ms(pace.percentileUs(99)));
}
QString paceVerdict(const CapturePace& pace) {
    if (pace.lost <= 0) return {};
    if (pace.queueDrops > pace.lost / 2)
        return trText("La file vidéo s’est remplie pendant le traitement. Vérifiez les temps d’envoi à l’encodeur et la charge GPU.");
    if (pace.sourceMisses > 0)
        return trText("Le fil de capture a manqué des échéances avant la file vidéo. Vérifiez le réveil et la lecture GPU.");
    // A long but harmless frame must not hide a different stall that lost frames.
    int stage = 0; const auto* weight = pace.missed;
    for (int index = 1; index < CapturePace::StageCount; ++index) if (weight[index] > weight[stage]) stage = index;
    switch (stage) {
    case CapturePace::Wake: return trText("Lors des pertes, le fil de capture est surtout réveillé en retard.");
    case CapturePace::Read: return trText("Lors des pertes, la lecture de l'écran est l'étape la plus lente.");
    case CapturePace::Output: return trText("Lors des pertes, les files de sortie, le tampon ou le disque prennent le plus de temps.");
    case CapturePace::Encode: return trText("Lors des pertes, l'encodeur ne suit pas toujours la cadence. Vérifiez les temps d'envoi et de récupération.");
    default: return trText("Lors des pertes, le traitement du son est l'étape la plus lente.");
    }
}
QString loadSummary(const MachineLoad& load) {
    QStringList parts;
    if (load.processor >= 0) parts << trText("processeur %1 %").arg(load.processor);
    if (load.memory >= 0) parts << trText("mémoire %1 %").arg(load.memory);
    if (load.graphics >= 0) parts << trText("carte graphique %1 %").arg(load.graphics) + (load.graphicsTop >= 5 && !load.graphicsTopName.isEmpty() ? trText(" (dont %1 %2 %)").arg(load.graphicsTopName).arg(load.graphicsTop) : QString());
    if (load.encoder >= 0) parts << trText("encodeur vidéo %1 %").arg(load.encoder);
    return parts.join(QStringLiteral(", "));
}
}
