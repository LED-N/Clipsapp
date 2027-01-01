#pragma once
#include <QString>
namespace clipsapp {
// Windows only. The full path of a process's executable; empty for one that cannot be looked at.
QString processPath(unsigned long pid);
// Captions change while the picker is open. Keep the corresponding live
// window identity in memory only, never in the saved recording profile.
void rememberVideoWindow(const QString& target,quintptr handle,unsigned long pid);
quintptr knownVideoWindow(const QString& target);
}
