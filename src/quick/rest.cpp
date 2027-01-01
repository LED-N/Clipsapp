#include "studio.h"
#ifdef Q_OS_WIN
#include <QtConcurrent/QtConcurrentRun>
#include <QQmlEngine>
#include <windows.h>
#endif

namespace clipsapp::quick {
#ifdef Q_OS_WIN
namespace {
// HeapOptimizeResources (Windows 8.1+). Some MinGW headers do not yet
// declare HEAP_OPTIMIZE_RESOURCES_INFORMATION. Release unused blocks of
// the process heaps only. Keep the scene graph and all active data warm.
bool returnFreeBlocks() {
    struct { DWORD version, flags; } info{1,0};
    constexpr auto optimizeResources=static_cast<HEAP_INFORMATION_CLASS>(3);
    return HeapSetInformation(nullptr,optimizeResources,&info,sizeof(info))!=FALSE;
}
}
#endif
void Studio::setupMemoryRest() {
#ifdef Q_OS_WIN
    auto* timer=new QTimer(this);
    auto* sweep=new QFutureWatcher<bool>(this);
    timer->setObjectName("memoryRest");
    timer->setSingleShot(true);
    // One opportunity per burst, never an idle poll. A reader already stays
    // warm for 750 ms after deselection or 5 s on a long pause.
    connect(m_deck,&Playback::resourcesReleased,timer,[timer] { timer->start(320); });
    connect(m_deck,&Playback::statusChanged,timer,[this,timer] {
        // Cancel immediately even when the window is not rendering.
        if (m_deck->playing()) timer->stop();
    });
    // Scrolling can load hundreds of thumbnails without ever creating
    // a player. Reuse the library's existing settled scroll anchor. Avoid
    // extra work per frame or while the same row remains at the top.
    for (auto* shelf:{&m_clips,&m_shots}) {
        const auto pause=[timer] { timer->start(1450); };
        connect(shelf,&Shelf::scrolled,timer,pause);
        connect(shelf,&Shelf::viewChanged,timer,pause);
    }
    connect(this,&QWindow::visibilityChanged,timer,[timer](QWindow::Visibility v) {
        if (v==QWindow::Hidden || v==QWindow::Minimized) timer->start(1700);
        else timer->stop();
    });
    connect(m_work,&Work::changed,timer,[this,timer,running=false]() mutable {
        const bool active=m_work->running();
        if (running && !active) timer->start(1500);
        running=active;
    });
    connect(&m_replay,&ReplayEngine::changed,timer,[this,timer,running=false]() mutable {
        const auto state=m_replay.state();
        const bool active=m_replay.exporting() || (state!=ReplayEngine::State::Idle && state!=ReplayEngine::State::Error);
        if (running && !active) timer->start(1500);
        running=active;
    });
    // Finish animation and hover feedback before launching a worker. No
    // frame requests, scene invalidation or GUI-thread heap sweep.
    connect(this,&QQuickWindow::afterAnimating,timer,[this,timer] {
        if (!timer->isActive()) return;
        // Don't keep rescheduling a stale request on every playback frame.
        if (m_deck->playing()) timer->stop();
        else if (timer->remainingTime()<220) timer->start(620);
    });
    connect(timer,&QTimer::timeout,this,[this,timer,sweep,last=QElapsedTimer()]() mutable {
        if (m_quitting || m_stopping || m_filesBusy || m_draggingFiles || m_scanning ||
            m_shotPending || m_region || m_stillTask.isRunning() || m_work->running() ||
            m_replay.exporting() || sweep->isRunning() || !m_deck->idleForCleanup()) return;
        const auto state=m_replay.state();
        if (state!=ReplayEngine::State::Idle && state!=ReplayEngine::State::Error) return;
        // Two closes can be less than one cooldown apart. Keep the final
        // request until the cooldown expires, then recheck ALL idle guards.
        // Leave enough margin for an early coarse-timer wakeup (up to 5%).
        constexpr int interval=3500;
        const auto elapsed=last.isValid()?last.elapsed():interval;
        if (elapsed<interval) {
            timer->start(qMax(620,interval-int(elapsed)+200));
            return;
        }
        auto* pool=QThreadPool::globalInstance();
        if (pool->activeThreadCount()>=pool->maxThreadCount()) return;
        // Reclaim unreachable QML delegates and their image wrappers before
        // asking Windows to return unused heap pages. Keep the scene intact.
        if (isVisible() && visibility()!=QWindow::Minimized)
            engine()->collectGarbage();
        last.start();
        sweep->setFuture(QtConcurrent::run(pool,returnFreeBlocks));
    });
    connect(sweep,&QFutureWatcher<bool>::finished,this,[this,sweep] { emit memoryReclaimed(sweep->result()); });
#endif
}
}
