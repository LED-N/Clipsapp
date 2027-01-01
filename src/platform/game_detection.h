#pragma once
#include <QString>
#include <QStringList>
#include <QHash>
#include <QSet>
namespace clipsapp {
// A version resource may include the terminator in its reported count, or omit it.
QString versionProductName(const wchar_t* value, qsizetype count);
// What says a program is a game, and the name its store gives it. "settled": its store answered for
// this very program, game or not, and nothing else is asked. "proof" says it in words, for a diagnostic.
struct GameFacts { bool game = false, settled = false; QString name, proof; };
// Looks where a game leaves traces: the programs the user follows, the manifests of Steam (beside
// the program, in its library) and of Epic (in "epicManifests", empty to leave them out), where and
// how it is installed, the files of a game engine beside it, the games Windows has recognised.
GameFacts gameFacts(const QString& executable, const QString& epicManifests = {});
// Local icon sources for library titles. The second overload is also used
// with isolated fixtures so tests never query a user's installed programs.
QHash<QString,QString> gameIconSources(const QSet<QString>& titles);
QHash<QString,QString> gameIconSources(const QSet<QString>& titles,const QStringList& candidates);
// The programs the user chose to start the replay with: games by their own word.
void declareGames(const QStringList& executables);
// Selected windows use their executable. On a screen, the program in front is a game when
// something proves it (gameFacts) and its window is large, or when it is in true full screen;
// the capture target never changes. "executable", when given, receives the program of the game found.
// "why" receives what proved it, in words for the journal.
QString detectCapturedGame(const QString& videoTarget, QString* executable = nullptr, QString* why = nullptr);
// The executables among these that run now, compared by full path, regardless of case and
// separators; a folder that only names a version may differ (programKey).
QStringList runningPrograms(const QStringList& executables);
// The identifiers of the processes that run this executable, by its exact path.
QList<qint64> programProcesses(const QString& executable);
}
