#include "ffmpeg_process.h"
#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
namespace clipsapp {
QString ffmpegExecutable() {
#ifdef Q_OS_WIN
    const QDir folder(QCoreApplication::applicationDirPath());
    return folder.exists(QStringLiteral("runtime/ffmpeg.exe")) ? folder.filePath(QStringLiteral("runtime/ffmpeg.exe")) : folder.filePath(QStringLiteral("ffmpeg.exe"));
#else
    return QStandardPaths::findExecutable("ffmpeg");
#endif
}
void watchFfmpeg(QProcess& process, QObject* owner, QByteArray& log, QByteArray& pending, std::function<void(qint64)> elapsedUs, std::function<void(qint64)> writtenBytes) {
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) { args->flags |= CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS; });
#endif
    QObject::connect(&process, &QProcess::readyReadStandardError, owner, [&process, &log] { log = (log + process.readAllStandardError()).right(32768); });
    QObject::connect(&process, &QProcess::readyReadStandardOutput, owner, [&process, &pending, elapsedUs = std::move(elapsedUs), writtenBytes = std::move(writtenBytes)] {
        pending += process.readAllStandardOutput();
        int newline;
        while ((newline = pending.indexOf('\n')) >= 0) {
            const auto line = pending.left(newline).trimmed(); pending.remove(0, newline + 1);
            // The size comes first in each report, the time after it.
            if (writtenBytes && line.startsWith("total_size=")) writtenBytes(line.mid(11).toLongLong());
            if (line.startsWith("out_time_us=")) elapsedUs(line.mid(12).toLongLong());
        }
        if (pending.size() > 4096) pending.clear();
    });
}
}
