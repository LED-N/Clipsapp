#pragma once
#include <QByteArray>
#include <QProcess>
#include <QString>
#include <functional>
namespace clipsapp {
// The FFmpeg program that exports and compressions run: in "runtime" for a published copy, beside
// the executable built from the sources, or the system's own outside Windows.
QString ffmpegExecutable();
// Sets up a process that runs FFmpeg with "-progress pipe:1": no window, and below the games so it
// never takes the processor from what is being played. The end of what it says on its error output
// is kept in "log"; each time it reports how far it got, "elapsedUs" is given that time, after
// "writtenBytes", when given, was told how much of the file is written.
// "log" and "pending" belong to "owner", which the connections end with.
void watchFfmpeg(QProcess& process, QObject* owner, QByteArray& log, QByteArray& pending, std::function<void(qint64)> elapsedUs, std::function<void(qint64)> writtenBytes = {});
}
