#include "playback.h"
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

namespace clipsapp::quick {
void Playback::stopAnalysis(bool wait) {
    if (m_stopStrip) *m_stopStrip=true;
    if (m_stopDetail) *m_stopDetail=true;
    m_stopStrip.reset(); m_stopDetail.reset();
    m_analysis.clear();
    if (wait) m_analysis.waitForDone();
    m_strip={}; m_detail={}; m_detailLength=0;
    m_recent.clear();
    emit samplesChanged();
}
void Playback::analyze() {
    if (m_stopStrip || m_path.isEmpty() || m_page!=3 || !m_ready) return;
    const auto stop=m_stopStrip=std::make_shared<std::atomic_bool>(false);
    // Never make sound wait for dozens of video seeks. Only a completed
    // analysis is cached, keyed by path, size and last modification time.
    if (const auto* cached=m_peaks.object(m_key)) {
        m_strip=*cached;
        emit samplesChanged();
    } else if (!m_info.audio.isEmpty()) {
        m_analysis.start([this,stop,path=m_path] {
            auto publish=[this,stop](const ClipAnalysis& audio,bool finished) {
                if (*stop) return;
                QMetaObject::invokeMethod(this,[this,stop,audio,finished] {
                    if (*stop) return;
                    if (!audio.error.isEmpty()) { emit failed(audio.error); return; }
                    m_strip.streams=audio.streams;
                    m_strip.peaks=audio.peaks;
                    if (finished && !audio.peaks.isEmpty()) {
                        const int cost=1+int(audio.peaks.size()*audio.peaks.first().size()*sizeof(float)/1024);
                        m_peaks.insert(m_key,new ClipAnalysis(audio),cost);
                    }
                    emit samplesChanged();
                },Qt::QueuedConnection);
            };
            auto result=analyzeAudio(path,*stop,{},[&](const ClipAnalysis& a){publish(a,false);});
            publish(result,true);
        });
    }
    m_analysis.start([this,stop,path=m_path,span=m_duration] {
        try {
            timelineImages(path,*stop,0,span,std::clamp(int(span/750),10,36),[this,stop](const ClipAnalysis& frame) {
                if (*stop) return;
                QMetaObject::invokeMethod(this,[this,stop,frame] {
                    if (*stop) return;
                    m_strip.thumbnails=frame.thumbnails;
                    m_strip.previews=frame.previews;
                    emit samplesChanged();
                },Qt::QueuedConnection);
            });
        } catch (const std::exception& error) {
            QMetaObject::invokeMethod(this,[this,stop,what=QString::fromUtf8(error.what())] {
                if (!*stop) emit failed(what);
            },Qt::QueuedConnection);
        }
    });
}
void Playback::viewRange(qint64 start,qint64 span) {
    if (m_stopDetail) *m_stopDetail=true;
    if (!m_ready || m_page!=3 || start<0 || span<1 || span>=m_duration) {
        m_detail={}; m_detailLength=0;
        emit samplesChanged(); return;
    }
    const auto stop=m_stopDetail=std::make_shared<std::atomic_bool>(false);
    m_analysis.start([this,stop,start,span,path=m_path] {
        if (*stop) return;
        try {
            const auto update=[this,stop,start,span](const ClipAnalysis& frame) {
                if (*stop) return;
                QMetaObject::invokeMethod(this,[this,stop,start,span,frame] {
                    if (*stop) return;
                    m_detail=frame; m_detailAt=start; m_detailLength=span;
                    emit samplesChanged();
                },Qt::QueuedConnection);
            };
            timelineImages(path,*stop,start,span,20,update);
        } catch (const std::exception&) {
            // The low-resolution strip is still valid. No export depends on the zoomed strip.
        }
    });
}
ReelLayer::ReelLayer(QQuickItem* parent) : QQuickPaintedItem(parent) {
    connect(this,&ReelLayer::geometryEdited,this,[this]{update();});
}
void ReelLayer::setPlayer(Playback* player) {
    if (m_player==player) return;
    if (m_player) disconnect(m_player,nullptr,this,nullptr);
    m_player=player;
    if (player) connect(player,&Playback::samplesChanged,this,[this]{update();});
    update(); emit playerChanged();
}
void ReelLayer::paint(QPainter* painter) {
    if (!m_player || m_player->m_duration<1 || width()<=0 || height()<=0 || m_span<=0) return;
    const auto& base=m_player->m_strip;
    const auto duration=m_player->m_duration;
    if (m_stream<0) {
        const auto& range=m_player->m_detail;
        const auto at=m_player->m_detailAt,length=m_player->m_detailLength;
        const int count=std::clamp(qRound(width()/(height()*16/9)),1,64);
        const auto choose=[](const ClipAnalysis& analysis,qreal ratio) -> QImage {
            if (analysis.thumbnails.isEmpty() || ratio<0 || ratio>=1) return {};
            return analysis.thumbnails.at(std::clamp(int(analysis.thumbnails.size()*ratio),0,int(analysis.thumbnails.size())-1));
        };
        QPainterPath edge;
        edge.addRoundedRect(boundingRect(),6,6);
        painter->setClipPath(edge);
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        for (int i=0;i<count;++i) {
            const qreal sec=m_start+m_span*(i+.5)/count;
            QImage frame;
            if (length>0 && length<=m_span*1.15) frame=choose(range,(sec-at)/length);
            if (frame.isNull()) frame=choose(base,sec/duration);
            if (frame.isNull()) continue;
            const auto left=qRound(i*width()/count);
            const QRectF target(left,0,qRound((i+1)*width()/count)-left-1,height());
            const QSizeF crop=target.size().scaled(frame.size(),Qt::KeepAspectRatio);
            painter->drawImage(target,frame,QRectF((frame.width()-crop.width())/2,(frame.height()-crop.height())/2,crop.width(),crop.height()));
        }
        return;
    }
    painter->setPen(QPen(m_tint,1.3,Qt::SolidLine,Qt::RoundCap));
    const auto track=base.streams.indexOf(m_stream);
    const auto centre=height()/2;
    if (track<0 || base.peaks.at(track).isEmpty() || m_level<=0) {
        painter->drawLine(QPointF(0,centre),QPointF(width(),centre));
        return;
    }
    const auto& peaks=base.peaks[track];
    for (qreal x=1;x<width();x+=2) {
        const int start=std::clamp(int((m_start+(x-1)*m_span/width())*peaks.size()/duration),0,int(peaks.size())-1);
        const int end=std::clamp(int((m_start+(x+1)*m_span/width())*peaks.size()/duration),start+1,int(peaks.size()));
        float sample=0;
        for (int i=start;i<end;++i) sample=std::max(sample,peaks[i]);
        const qreal amplitude=std::max(.45,std::sqrt(std::min(1.,sample*m_level))*centre);
        painter->drawLine(QPointF(x,centre-amplitude),QPointF(x,centre+amplitude));
    }
}
}
