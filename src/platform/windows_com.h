#pragma once
// Windows only: what the files that talk to COM interfaces share.
#include <windows.h>
#include "core/i18n.h"
#include <QString>
#include <stdexcept>
namespace clipsapp {
// Holds one reference to a COM object, released when it goes or when another is written in its place.
template<class T> struct Com {
    T* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() { reset(); }
    void reset() { if (p) p->Release(); p = nullptr; }
    // Where a function writes the object it hands out: what was held before is released first.
    T** out() { reset(); return &p; }
    T* operator->() const { return p; }
};
// A call that failed throws, with what it was doing and the code Windows gave.
inline void check(HRESULT code, const char* operation) {
    if (FAILED(code)) throw std::runtime_error(QString("%1 (Windows 0x%2)").arg(trText(operation)).arg(quint32(code), 8, 16, QLatin1Char('0')).toStdString());
}
}
