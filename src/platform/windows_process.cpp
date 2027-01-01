#include "windows_process.h"
#include <windows.h>
#include <QCache>
#include <QDir>
#include <QMutex>
namespace clipsapp {
namespace {
struct VideoWindow { quintptr handle; DWORD pid; };
QMutex windowsLock;
QCache<QString,VideoWindow> recentWindows(128);
}
void rememberVideoWindow(const QString& target,quintptr handle,unsigned long pid) {
    QMutexLocker lock(&windowsLock);
    recentWindows.insert(target,new VideoWindow{handle,pid});
}
quintptr knownVideoWindow(const QString& target) {
    VideoWindow entry;
    {
        QMutexLocker lock(&windowsLock);
        const auto* cached=recentWindows.object(target);
        if (!cached) return 0;
        entry=*cached;
    }
    const auto window=reinterpret_cast<HWND>(entry.handle);
    DWORD pid=0;
    if (!IsWindowVisible(window) || !GetWindowThreadProcessId(window,&pid) || pid!=entry.pid) return 0;
    const auto path=target.section('|',0,0).mid(7);
    if (path.isEmpty() || processPath(pid).compare(QDir::toNativeSeparators(path),Qt::CaseInsensitive)) return 0;
    return entry.handle;
}
QString processPath(unsigned long pid) {
    const HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid));
    if (!handle) return {};
    wchar_t path[32768]; DWORD size = 32768;
    const bool ok = QueryFullProcessImageNameW(handle, 0, path, &size); CloseHandle(handle);
    return ok ? QString::fromWCharArray(path, int(size)) : QString();
}
}
