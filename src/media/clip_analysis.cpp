#include "clip_analysis.h"
#include "clip_reader.h"
#include <algorithm>
#include <QElapsedTimer>
#include <cmath>
#include <utility>
namespace clipsapp {
QVector<QImage> timelineImages(const QString& path,const std::atomic_bool& stop,qint64 start,qint64 span,int count,const PreviewProgress& progress) {
    ClipAnalysis partial;
    if(stop||span<=0||count<1)return {};
    // The filmstrip never plays audio and shares no full-size frame queue
    // with the editor. A single decoder bounds the cost on large originals.
    // Keep a sparse index of the pictures that would otherwise be discarded
    // while reading the filmstrip. No additional reader, seek or decoded packet.
    // 96 thumbnails of at most 192 x 108 take under 8 MiB for the whole clip.
    constexpr int limit=96;
    const auto period=std::max<qint64>(41,(span+limit-1)/limit);
    ClipReader::Snapshot observer;
    if (progress) {
        observer.wants=[&](qint64 t) {
            if (t<start || t>=start+span || stop || partial.previews.size()>=limit) return false;
            const auto bin=start+((t-start)/period)*period;
            const auto found=std::as_const(partial.previews).lowerBound(bin);
            return found==partial.previews.cend() || found.key()>=bin+period;
        };
        observer.keep=[&](qint64 t,const QImage& frame) {
            partial.previews.insert(t,frame.scaled(QSize(192,108),Qt::KeepAspectRatio,Qt::FastTransformation));
        };
    }
    ClipReader video(path,std::move(observer));
    // The progressive editor also reuses these for transient scrub feedback.
    video.setFrameOutput({progress?QSize(256,144):QSize(144,82),{},false});
    // Cover the whole span first, then refine between those samples. Publish in small batches.
    auto& cells=partial.thumbnails;cells.resize(count);
    for(int stride:{4,2,1}) {
        for(int i=stride==4?0:stride;i<count&&!stop;i+=stride==4?4:stride*2) {
            const qint64 at=start+i*span/count;
            video.seek(at);video.readUntil(std::min(video.info().durationMs,at+1),stop,true,-1,at);
            if(stop)return {};
            const auto frame=video.frameAt(at);if(frame.isNull())continue;
            for(int j=i;j<std::min(count,i+stride);++j)cells[j]=frame;
            if(progress&&i==0&&stride==4)progress(partial);
        }
        if(progress&&!stop)progress(partial);
    }
    return cells;
}
static ClipAnalysis readPeaks(const QString& path,const std::atomic_bool& stop,std::optional<QList<int>> audioStreams,const PreviewProgress& progress,qint64& duration) {
    ClipAnalysis result;
    try {
        ClipInfo info;
        {
            // Waveforms never decode video. Each track keeps at most 1,400
            // peaks; PCM is consumed in 100 ms blocks and then discarded.
            ClipReader audio(path, false, true); info = audio.info();
            duration=info.durationMs;
            QElapsedTimer partial;
            partial.start();
            if (audioStreams) {
                info.audio.erase(std::remove_if(info.audio.begin(), info.audio.end(), [&](const auto& track) { return !audioStreams->contains(track.stream); }), info.audio.end());
                audio.setAudioTracks(defaultEdit(info).tracks);
            }
            const int bins = int(std::min<qint64>(1400, std::max<qint64>(1, info.durationMs / 20)));
            for (const auto& track : info.audio) { result.peaks.append(QVector<float>(bins, 0)); result.streams.append(track.stream); }
            std::vector<float> samples(4800 * 2);
            for (qint64 ms = 0; !info.audio.isEmpty() && ms < info.durationMs && !stop; ms += 100) {
                const int count = int(std::min<qint64>(100, info.durationMs - ms) * 48);
                audio.readUntil(std::min(info.durationMs, ms + 200), stop);
                for (int track = 0; track < info.audio.size() && !stop; ++track) {
                    audio.mix(ms * 48, count, {{info.audio[track].stream, {}, 1, false}}, samples.data());
                    for (int frame = 0; frame < count; ++frame) {
                        const int bin = int(std::min<qint64>(bins - 1, (ms * 48 + frame) * bins / (info.durationMs * 48)));
                        result.peaks[track][bin] = std::max(result.peaks[track][bin], std::max(std::abs(samples[size_t(frame) * 2]), std::abs(samples[size_t(frame) * 2 + 1])));
                    }
                }
                if (progress && !stop && partial.elapsed()>=130) {
                    progress(result);
                    partial.restart();
                }
            }
        }
    } catch (const std::exception& error) { if (!stop) result.error = QString::fromUtf8(error.what()); }
    return result;
}
ClipAnalysis analyzeAudio(const QString& path,const std::atomic_bool& stop,std::optional<QList<int>> audioStreams,const PreviewProgress& progress) {
    qint64 duration=0;
    return readPeaks(path,stop,std::move(audioStreams),progress,duration);
}
ClipAnalysis analyzeClip(const QString& path,const std::atomic_bool& stop,std::optional<QList<int>> audioStreams,const PreviewProgress& progress) {
    qint64 duration=0;
    auto result=readPeaks(path,stop,std::move(audioStreams),progress,duration);
    if (stop || !result.error.isEmpty()) return result;
    try {
        if (progress) {
            progress(result);
            const int cells=std::clamp(int(duration/750),10,36);
            result.thumbnails=timelineImages(path,stop,0,duration,cells,[&](const ClipAnalysis& portion) {
                result.previews=portion.previews;
                result.thumbnails=portion.thumbnails;
                progress(result);
            });
        } else if(!stop)
            result.thumbnails=timelineImages(path,stop,0,duration,int(std::clamp<qint64>(duration/250,1,10)));
    } catch (const std::exception& error) { if (!stop) result.error = QString::fromUtf8(error.what()); }
    return result;
}
}
