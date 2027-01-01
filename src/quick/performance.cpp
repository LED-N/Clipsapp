#include "studio.h"
#include "core/i18n.h"
#include "capture/history.h"
#include "platform/system_load.h"
#include "ui/diagnostic_report.h"
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QStandardPaths>
#include <QtConcurrent/QtConcurrentRun>
#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#endif

namespace clipsapp::quick {
QVariantMap Studio::memoryUsage() const {
    // Called only by the visible diagnostics page. A cheap process snapshot
    // needs neither a heap walk nor a periodic sampler while in the tray.
    QVariantMap usage;
#ifdef Q_OS_WIN
    // PROCESS_MEMORY_COUNTERS_EX2 is missing in some MinGW SDKs. Older
    // Windows versions can still report total working set and private commit.
    struct Counters {
        PROCESS_MEMORY_COUNTERS_EX base{};
        SIZE_T residentPrivate=0;
        ULONG64 sharedCommit=0;
    } counters;
    auto* out=reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters);
    out->cb=sizeof(counters);
    auto handle=GetCurrentProcess();
    if (GetProcessMemoryInfo(handle,out,sizeof(counters)) ||
        GetProcessMemoryInfo(handle,out,sizeof(counters.base))) {
        const auto total=counters.base.WorkingSetSize;
        const auto own=counters.residentPrivate;
        usage["total"]=qint64(total);
        usage["commit"]=qint64(counters.base.PrivateUsage);
        if (own>0 && own<=total) usage["resident"]=qint64(own);
    }
#endif
    const auto active=m_replay.replaying();
    usage["active"]=active;
    usage["disk"]=active && m_replayOnDisk;
    usage["buffer"]=active ? m_replay.stats().bytes : 0;
    return usage;
}
void Studio::setupDiagnostics() {
    connect(&m_replay,&ReplayEngine::changed,this,&Studio::samplePerformance);
    if (auto* history=m_replay.history()) {
        connect(history,&History::writeFailed,this,[this] {
            toast(trText("Mesures non enregistrées"),trText("Vérifiez les droits d’écriture et l’espace disponible."),"warn");
        });
        connect(history,&History::exported,this,[this](const QString& path,const QString& error) {
            if (path.isEmpty()) toast(trText("Export impossible"),error,"warn");
            else toast(trText("Mesures exportées"),QFileInfo(path).fileName(),"ok",trText("Dossier"),[this,path]{reveal(path);});
        });
    }
}
void Studio::samplePerformance() {
    if (m_replay.state()==ReplayEngine::State::Starting) {
        m_samples.clear(); m_sampleTime.invalidate(); emit performanceChanged(); return;
    }
    if (m_replay.state()!=ReplayEngine::State::Running) return;
    if (!m_sampleTime.isValid()) {
        m_sampleTime.start();
        m_samples={{0,{}}};
    }
    const auto now=m_sampleTime.elapsed();
    if (now-m_samples.last().time<330) return;
    const auto pace=m_replay.pace();
    if (pace.images<=m_samples.last().pace.images) return;
    m_samples.append({now,pace});
    while (m_samples.size()>2 && m_samples[1].time<=now-60000) m_samples.removeFirst();
    emit performanceChanged();
}
QVariantMap Studio::performance() const {
    QVariantMap data{{"history",bool(m_replay.history())},{"valid",m_samples.size()>1}};
    if (m_samples.size()<2) return data;
    const auto& begin=m_samples.first();
    const auto& end=m_samples.last();
    CapturePace delta;
    const qint64 frames=end.pace.images-begin.pace.images;
    delta.images=frames;
    delta.lost=end.pace.lost-begin.pace.lost;
    for (int i=0;i<CapturePace::bins;++i)
        delta.histogram[i]=end.pace.histogram[i]-begin.pace.histogram[i];
    QVariantList samples;
    double maxMs=16;
    for (int i=1;i<m_samples.size();++i) {
        const auto& a=m_samples.at(i-1); const auto& b=m_samples.at(i);
        const auto time=[&](CapturePace::Stage stage) {
            return (b.pace.sumUs[stage]-a.pace.sumUs[stage])/(1000.*std::max<qint64>(1,b.pace.images-a.pace.images));
        };
        const double read=time(CapturePace::Read), encode=time(CapturePace::Encode);
        samples.append(QVariantMap{{"time",1.-(end.time-b.time)/60000.},{"read",read},{"encode",encode}});
        maxMs=std::max({maxMs,read,encode});
    }
    data["fps"]=qRound(1000.*frames/std::max<qint64>(1,end.time-begin.time));
    data["lost"]=delta.lostShare()*100;
    data["delay"]=delta.percentileUs(95)/1000.;
    data["samples"]=samples;
    data["ceiling"]=4*qCeil(maxMs/4);
    return data;
}
void Studio::copyDiagnostic() {
    if (std::exchange(m_diagnosing,true)) return;
    emit performanceChanged();
    QtConcurrent::run([]{return measureLoad(1000);}).then(this,[this](const MachineLoad& load){
        m_diagnosing=false;
        int count=0;
        QApplication::clipboard()->setText(diagnosticReport(m_saved,m_replay,load,m_replayError,&count));
        emit performanceChanged();
        toast(trText("Diagnostic copié"),count?trText("%1 point(s) à vérifier.").arg(count):trText("Votre dossier personnel a été anonymisé."),"copy");
    });
}
void Studio::exportMeasures() {
    if (auto history=m_replay.history()) history->exportTo(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
}
}
