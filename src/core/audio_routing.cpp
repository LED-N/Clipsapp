#include "audio_routing.h"
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
namespace clipsapp {
QString applicationIdentity(const QString& executable) {
    static const QRegularExpression version(QStringLiteral("\\d+(?:\\.\\d+)+"));
    auto parts = QString(executable).replace('\\', '/').toCaseFolded().split('/');
    for (int index = 0; index + 1 < parts.size(); ++index) parts[index].replace(version, QStringLiteral("#"));
    return parts.join('/');
}
AudioCapturePlan planAudioCapture(const QList<AudioProcess>& processes, const QList<quint32>& sessions,
                                  const QStringList& exclusions, quint32 ownPid) {
    QHash<quint32, AudioProcess> graph; QSet<QString> paths;
    for (const auto& path : exclusions) paths.insert(applicationIdentity(path));
    QSet<quint32> blocked, hasBlockedChild;
    for (const auto& process : processes) {
        graph.insert(process.pid, process);
        if (process.pid == ownPid || paths.contains(applicationIdentity(process.executable))) blocked.insert(process.pid);
    }
    // A parent born after its child is another process that took the number of the real one, gone.
    const auto parentOf = [&](quint32 pid) -> quint32 {
        const auto child = graph.value(pid); const auto parent = graph.constFind(child.parent);
        if (parent == graph.constEnd()) return 0;
        return child.created && parent->created && parent->created > child.created ? 0 : child.parent;
    };
    auto ancestors = [&](quint32 pid) {
        QList<quint32> result; QSet<quint32> seen;
        for (int budget = 0; pid && budget < 256 && !seen.contains(pid); ++budget) {
            seen.insert(pid); result.append(pid); pid = parentOf(pid);
        }
        return result;
    };
    for (auto pid : blocked) for (auto ancestor : ancestors(pid)) hasBlockedChild.insert(ancestor);
    QSet<quint32> candidates;
    for (auto pid : sessions) {
        if (!graph.contains(pid) || graph.value(pid).executable.isEmpty() || hasBlockedChild.contains(pid)) continue;
        bool excluded = false; for (auto ancestor : ancestors(pid)) if (blocked.contains(ancestor)) { excluded = true; break; }
        if (!excluded) candidates.insert(pid);
    }
    AudioCapturePlan plan;
    for (auto pid : candidates) {
        QList<quint32> holders; for (auto ancestor : ancestors(pid)) if (ancestor != pid && candidates.contains(ancestor)) holders.append(ancestor);
        if (holders.isEmpty()) plan.roots.append(pid); else plan.covered.insert(pid, holders);
    }
    std::sort(plan.roots.begin(), plan.roots.end()); return plan;
}
bool soundMissingFrom(const AudioBlocks& sound, const AudioBlocks& carrier) {
    // Heard: louder than -60 dB. Silent: under -100 dB, the zeros of a process that plays nothing.
    constexpr float heard = 1e-3f, silent = 1e-5f;
    int missing = 0;
    for (auto it = sound.cbegin(); it != sound.cend(); ++it) {
        if (it.value() <= heard) continue;
        // The block itself and its neighbours: the two streams are not cut at the same samples.
        bool quiet = true;
        for (qint64 block = it.key() - 1; block <= it.key() + 1 && quiet; ++block) { const auto found = carrier.constFind(block); quiet = found != carrier.constEnd() && *found < silent; }
        if (quiet && ++missing >= 5) return true;
    }
    return false;
}
}
