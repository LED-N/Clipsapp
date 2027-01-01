#include "studio.h"
#include "media/clip_reader.h"
#include <QtConcurrent/QtConcurrentRun>

namespace clipsapp::quick {
// Only the last requested position survives a busy worker. The one live
// preview belongs to the hovered delegate, not to the playback transport.
void Studio::setupSkimming() {
    m_stillPool.setMaxThreadCount(1);
    m_stillPool.setThreadPriority(QThread::LowPriority);
    m_stillPool.setExpiryTimeout(1400);
    connect(&m_stillTask,&QFutureWatcher<QImage>::finished,this,[this] {
        auto stop=std::exchange(m_stillStop,{});
        const auto result=m_stillTask.future().takeResult();
        if (!stop->load() && m_stillOwner) {
            if (!result.isNull()) {
                m_art->badges["skim"]=result;
                emit skimmed(m_stillOwner,QString("image://art/badge/skim/%1").arg(++m_stillSerial),m_stillTime);
            }
        }
        // An event dispatched above may already have scheduled a fresh task.
        if (m_stillOwner && m_stillWanted>=0 && !m_stillStop && (stop->load() || m_stillTime!=m_stillWanted))
            pullStill();
    });
}
void Studio::endSkim(QObject* owner) {
    if (owner && owner!=m_stillOwner) return;
    if (m_stillStop) *m_stillStop=true;
    m_stillOwner.clear(); m_stillPath.clear(); m_stillWanted=-1;
    m_art->badges.remove("skim");
}
void Studio::skim(QObject* owner,const QString& path,double position) {
    if (!owner || !isVisible() || visibility()==QWindow::Minimized || m_filesBusy || m_quitting ||
        m_deck->playing() || !std::isfinite(position)) return;
    const auto* clip=m_clips.item(path);
    if (!clip || clip->duration()<=0) return;
    const auto time=qRound64(std::clamp(position,0.,1.)*std::max<qint64>(0,clip->duration()-50));
    if (m_stillOwner!=owner || path!=m_stillPath) {
        endSkim();
        m_stillOwner=owner; m_stillPath=path;
    } else if (time==m_stillWanted) return;
    m_stillWanted=time;
    if (!m_stillStop) pullStill();
}
void Studio::pullStill() {
    const auto path=m_stillPath;
    const auto time=m_stillTime=m_stillWanted;
    const auto stop=m_stillStop=std::make_shared<std::atomic_bool>(false);
    m_stillTask.setFuture(QtConcurrent::run(&m_stillPool,[path,time,stop]() -> QImage {
        if (stop->load()) return {};
        try {
            ClipReader reader(path,ClipReader::Snapshot{});
            if (stop->load()) return {};
            reader.setFrameOutput({{480,270},{}});
            reader.seek(time);
            reader.readUntil(time+1,*stop,true,-1,time);
            if (!stop->load()) return reader.frameAt(time);
        } catch (const std::exception&) {
            // An unseekable frame leaves the regular thumbnail visible.
        }
        return {};
    }));
}
}
