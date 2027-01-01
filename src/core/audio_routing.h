#pragma once
#include <QHash>
#include <QList>
#include <QStringList>
namespace clipsapp {
// A process as the list of Windows gives it. Its creation time, when known, tells a parent from a
// process that only took the number of a parent gone since: Windows hands numbers out again.
struct AudioProcess { quint32 pid = 0, parent = 0; QString executable; qint64 created = 0; };
// What names an application across its updates: its path, whatever the case or the separators,
// with the version numbers of its folders set aside. Discord moves from "app-1.0.9261" to
// "app-1.0.9262" when it updates, and stays the same application.
QString applicationIdentity(const QString& executable);
// WASAPI captures a process tree. The roots are disjoint trees, none holding an excluded process
// (nor an excluded descendant). A process with sound inside one of them is not captured twice: it
// is listed in `covered` with the ancestors that have sound too, the nearest first, the root last.
// Windows does not always see the same parents as its list of processes: a game started through
// an anti-cheat service is not in the tree of its launcher. Whoever captures is told so by
// soundMissingFrom() and then captures that process apart.
struct AudioCapturePlan { QList<quint32> roots; QHash<quint32, QList<quint32>> covered; };
AudioCapturePlan planAudioCapture(const QList<AudioProcess>& processes, const QList<quint32>& sessions,
                                  const QStringList& exclusions, quint32 ownPid);
// The loudest sample of each tenth of a second of a stream (4800 samples at 48 kHz), by its place
// on the clock of the capture.
using AudioBlocks = QHash<qint64, float>;
constexpr qint64 audioBlockSamples = 4800;
// Whether a process was heard where the tree that should hold it was perfectly silent, around the
// same moment, for half a second at least: then that tree does not hold it. A tree that holds it
// is never silent while it plays, so its sound is never taken twice.
bool soundMissingFrom(const AudioBlocks& sound, const AudioBlocks& carrier);
}
