#pragma once
#include <QElapsedTimer>
#include <QEventLoop>
#include <QMutex>
#include <QQuickWindow>
#include <QScreen>
#include <QTimer>
#include <QDebug>
#include <algorithm>
#include <vector>
#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#include <malloc.h>
#endif

// Opt-in measurements, only in the test program. Frame times are Qt submissions,
// never presented as application FPS or an end-to-end hardware latency.
class QuickMetrics {
    QElapsedTimer clock;
    QMutex gate;
    std::vector<qint64> ticks;
    QMetaObject::Connection link;
    qint64 begin=0;
    static double ms(qint64 ns) { return qRound64(ns/10000.)/100.; }
public:
    ~QuickMetrics() { QObject::disconnect(link); }
    void attach(QQuickWindow& window) {
        ticks.reserve(2048);
        clock.start();
        link=QObject::connect(&window,&QQuickWindow::frameSwapped,&window,[this] {
            QMutexLocker lock(&gate);
            ticks.push_back(clock.nsecsElapsed());
        },Qt::DirectConnection);
    }
    // Start-to-submit latency of the *next* interaction following an idle
    // period. No driver stall, forced render or artificial input is involved.
    void startAction() {
        QMutexLocker lock(&gate);
        ticks.clear();
        begin=clock.nsecsElapsed();
    }
    void endAction(const QString& step) {
        QMutexLocker lock(&gate);
        std::vector<qint64> deltas;
        // Only include the 300 ms transition, not the gap until the next event.
        for (size_t i=1;i<ticks.size();++i)
            if (ticks[i]-begin<300000000) deltas.push_back(ticks[i]-ticks[i-1]);
        std::sort(deltas.begin(),deltas.end());
        const auto p95=deltas.empty() ? -1. : ms(deltas[(deltas.size()-1)*95/100]);
        qInfo().noquote()<<"ACTION"<<step<<"first"<<(ticks.empty()?-1.:ms(ticks.front()-begin))
                         <<"p95"<<p95<<"frames"<<ticks.size();
    }
    static void settle(int duration) {
        QEventLoop loop;
        QTimer::singleShot(duration,Qt::PreciseTimer,&loop,&QEventLoop::quit);
        loop.exec();
    }
    static qint64 cpuTicks() {
#ifdef Q_OS_WIN
        FILETIME created,exit,kernel,user;
        const auto ticks=[](FILETIME stamp) { return (qint64(stamp.dwHighDateTime)<<32)+stamp.dwLowDateTime; };
        if (GetProcessTimes(GetCurrentProcess(),&created,&exit,&kernel,&user)) return ticks(kernel)+ticks(user);
#endif
        return 0;
    }
    static void memory(const QString& step) {
#ifdef Q_OS_WIN
        PROCESS_MEMORY_COUNTERS_EX usage{};
        usage.cb=sizeof(usage);
        auto handle=GetCurrentProcess();
        if (!GetProcessMemoryInfo(handle,reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&usage),sizeof(usage))) return;
        SYSTEM_INFO system; GetSystemInfo(&system);
        const auto pagesize=system.dwPageSize;
        DWORD bytes=DWORD(sizeof(PSAPI_WORKING_SET_INFORMATION)+(usage.WorkingSetSize/pagesize+2048)*sizeof(PSAPI_WORKING_SET_BLOCK));
        std::vector<ULONG_PTR> buffer(bytes/sizeof(ULONG_PTR)+1);
        auto* const ws=reinterpret_cast<PSAPI_WORKING_SET_INFORMATION*>(buffer.data());
        qint64 own=-1;
        if (QueryWorkingSet(handle,ws,bytes)) {
            own=0;
            for (size_t i=0;i<ws->NumberOfEntries;++i) if (!ws->WorkingSetInfo[i].Shared) own+=pagesize;
        }
        auto mib=[](qint64 b){return qRound64(10.*b/1048576)/10.;};
        qInfo().noquote()<<"MEM"<<step<<"resident-total"<<mib(usage.WorkingSetSize)<<"resident-private"<<mib(own)
                         <<"commit-private"<<mib(usage.PrivateUsage)<<"MiB";
        if (qEnvironmentVariableIsSet("CLIPSAPP_QA_MEMORY")) {
            DWORD handles=0;
            if (GetProcessHandleCount(handle,&handles))
                qInfo().noquote()<<"OBJECTS"<<step<<"handles"<<handles<<"GDI"<<GetGuiResources(handle,GR_GDIOBJECTS)
                                 <<"USER"<<GetGuiResources(handle,GR_USEROBJECTS);
            HEAP_SUMMARY summary{};
            summary.cb=sizeof(summary);
            if (HeapSummary(GetProcessHeap(),0,&summary))
                qInfo().noquote()<<"HEAP"<<step<<"allocated"<<mib(summary.cbAllocated)<<"committed"<<mib(summary.cbCommitted)<<"MiB";
            if (HeapSummary(reinterpret_cast<HANDLE>(_get_heap_handle()),0,&summary))
                qInfo().noquote()<<"CRT"<<step<<"allocated"<<mib(summary.cbAllocated)<<"committed"<<mib(summary.cbCommitted)<<"MiB";
        }
#else
        Q_UNUSED(step);
#endif
    }
    template<typename Action> void measure(const QString& name,Action f,int duration=460) {
        const auto cpu=cpuTicks();
        {
            QMutexLocker lock(&gate);
            ticks.clear(); begin=clock.nsecsElapsed();
        }
        f();
        const auto call=clock.nsecsElapsed()-begin;
        settle(duration);
        QMutexLocker lock(&gate);
        std::vector<qint64> deltas;
        for (size_t i=1;i<ticks.size();++i) if (ticks[i]-begin<qint64(duration)*1000000)
            deltas.push_back(ticks[i]-ticks[i-1]);
        // A redraw after the end of an animation is not a dropped animation frame.
        // Keep the gap and both timestamps so it is possible to tell them apart.
        for (size_t i=0;i<deltas.size();++i)
            if (deltas[i]>30000000 && name=="open-editor")
                qInfo().noquote()<<"GAP"<<name<<ms(ticks[i]-begin)<<"to"<<ms(ticks[i+1]-begin)<<"ms";
        std::sort(deltas.begin(),deltas.end());
        auto sample=[&](double q){return deltas.empty()?0.:ms(deltas[size_t((deltas.size()-1)*q)]);};
        qInfo().noquote()<<"TIME"<<name<<"handler"<<ms(call)<<"first"<<(ticks.empty()?-1.:ms(ticks[0]-begin))
                         <<"frames"<<ticks.size()<<"p50"<<sample(.5)<<"p95"<<sample(.95)<<"max"<<sample(1)
                         <<"cpu-ms"<<(cpuTicks()-cpu)/1.e4;
    }
};
