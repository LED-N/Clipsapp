#include "playback.h"
#include "art.h"
#include <QSGImageNode>
#include <QSGTexture>
#include <QFileInfo>
#include <algorithm>
#include <limits>

namespace clipsapp::quick {
FrameItem::FrameItem(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents,true);
    connect(this,&FrameItem::radiusChanged,this,&FrameItem::update);
}
void FrameItem::setPlayer(Playback* player) {
    if (m_player==player) return;
    if (m_player) disconnect(m_player,nullptr,this,nullptr);
    m_player=player;
    if (player) connect(player,&Playback::frameChanged,this,&FrameItem::update);
    update(); emit playerChanged();
}
QSGNode* FrameItem::updatePaintNode(QSGNode* oldNode,UpdatePaintNodeData*) {
    auto* node=static_cast<QSGImageNode*>(oldNode);
    const auto image=m_player ? m_player->frame() : QImage();
    if (image.isNull() || !window()) { delete node; m_uploaded=0; return nullptr; }
    const qreal radius=m_corner>0 && height()>0 && width()>0 ? m_corner/height() : 0;
    if (!node || m_uploaded!=image.cacheKey() || m_uploadedRadius!=radius) {
        auto* texture=radius>0 ? window()->createTextureFromImage(rounded(image,qreal(image.width())/image.height(),radius))
                               : window()->createTextureFromImage(image,QQuickWindow::TextureIsOpaque);
        if (!texture) return node;
        if (!node) node=window()->createImageNode();
        auto* previous=m_uploaded && oldNode ? node->texture() : nullptr;
        node->setOwnsTexture(false);
        node->setTexture(texture);
        delete previous;
        node->setOwnsTexture(true);
        node->setFiltering(QSGTexture::Linear);
        m_uploaded=image.cacheKey();
        m_uploadedRadius=radius;
    }
    const auto target=QSizeF(image.size()).scaled(boundingRect().size(),Qt::KeepAspectRatio);
    const QRectF box((width()-target.width())/2,(height()-target.height())/2,target.width(),target.height());
    node->setRect(box);
    return node;
}
Playback::Playback(Index& index, AppConfig& config,QQuickWindow* window,bool audio)
    : QObject(window),m_index(index),m_config(config),m_window(window),m_audio(audio),m_volume(config.playbackVolume) {
    m_analysis.setMaxThreadCount(2);
    m_analysis.setThreadPriority(QThread::LowPriority);
    m_analysis.setExpiryTimeout(2000);
    connect(&m_noise,&TrackDenoiser::finished,this,[this](const QString& path,int stream,TrackDenoise mode) {
        if (path!=m_path) return;
        for (auto& track : m_edit.tracks) {
            if (track.stream!=stream || track.denoise==mode) continue;
            settle(); note(); track.denoise=mode; modified(); settle();
            return;
        }
        configurePlayer(); emit editChanged();
    });
    connect(&m_noise,&TrackDenoiser::failed,this,[this](const QString& path,int stream,TrackDenoise mode,const QString& error) {
        if (path!=m_path) return;
        for (auto& track : m_edit.tracks)
            if (track.stream==stream && track.denoise==mode) track.denoise=TrackDenoise::None;
        modified();
        emit failed(error);
    });
    connect(window,&QWindow::visibilityChanged,this,[this](QWindow::Visibility v) {
        if (v==QWindow::Hidden || v==QWindow::Minimized) { pause(); m_release.start(); }
        else if (m_wanted && !m_path.isEmpty()) { m_release.stop(); load(); }
    });
    m_seekTimer.setSingleShot(true);
    m_seekTimer.setTimerType(Qt::PreciseTimer);
    m_seekTimer.setInterval(32);
    connect(&m_seekTimer,&QTimer::timeout,this,&Playback::finishSeek);
    m_cleanup.setInterval(22);
    connect(&m_cleanup,&QTimer::timeout,this,[this] { releaseRetired(false); });
    m_release.setInterval(750); m_release.setSingleShot(true);
    connect(&m_release,&QTimer::timeout,this,[this] {
        flush(); retire(); stopAnalysis();
        // Keep only the last library image across a long multi-selection.
        // No decoder, audio device or frame queue survives the grace period.
        if (m_page!=0 || !m_window->isVisible() || m_window->visibility()==QWindow::Minimized ||
            m_frame.width()>640 || m_frame.height()>360 || !m_media) {
            m_frame={}; emit frameChanged();
        }
        emit statusChanged();
    });
    m_group.setInterval(350); m_group.setSingleShot(true);
    m_draftTimer.setInterval(640); m_draftTimer.setSingleShot(true);
    connect(&m_draftTimer,&QTimer::timeout,this,&Playback::flush);
}
Playback::~Playback() { stop(true); }
void Playback::retire() {
    m_seekTimer.stop(); m_deferred=false;
    m_jump.invalidate(); m_scrub={};
    if (!m_player) return;
    // Do not join the codec worker from a click handler. Stop invalidates its
    // pending seeks right away. Reap only workers which have actually returned.
    auto* player=std::exchange(m_player,nullptr);
    disconnect(player,nullptr,this,nullptr);
    player->stop(); m_retired.append(player); m_cleanup.start();
    m_ready=false; m_playing=false; m_result=false; m_playOnLoad=false;
}
bool Playback::idleForCleanup() const {
    if (m_playing || m_deferred || m_playOnLoad || !m_retired.isEmpty() || m_analysis.activeThreadCount()) return false;
    if (!m_player) return !m_wanted || !m_window->isVisible() || m_window->visibility()==QWindow::Minimized;
    const auto state=m_player->snapshot();
    return state.parked && !state.loading && !state.playing;
}
void Playback::releaseRetired(bool wait) {
    const bool retiring=!m_retired.isEmpty();
    for (qsizetype i=m_retired.size()-1;i>=0;--i)
        if (wait || m_retired[i]->idle()) delete m_retired.takeAt(i);
    if (m_retired.isEmpty()) m_cleanup.stop();
    if (!wait && m_wanted && !m_player && !m_release.isActive()) load();
    if (!wait && retiring && !m_player && m_retired.isEmpty()) emit resourcesReleased();
}
void Playback::stop(bool wait) {
    m_release.stop(); m_wanted=false;
    endShareRange(); flush(); retire(); releaseRetired(wait); stopAnalysis(wait); m_noise.cancelAll();
    m_media.clear(); m_path.clear(); m_key.clear(); m_game.clear(); m_frame={}; m_info={}; m_edit={}; m_default={};
    m_position=m_duration=m_from=m_to=0; m_error.clear(); m_omit=false;
    m_undo.clear(); m_redo.clear(); m_dirty=false; m_changed=false; m_customRange=false;
    emit sourceChanged(); emit rangeChanged(); emit statusChanged(); emit frameChanged(); emit positionChanged(); emit editChanged(); emit marksChanged();
}
void Playback::select(MediaItem* media) {
    if (!media || (m_page==0 && m_collapsed) || (m_page!=0 && m_page!=3 && m_page!=11)) {
        m_wanted=false;
        if (m_player && !m_release.isActive()) { pause(); m_release.start(); }
        return;
    }
    m_release.stop();
    const auto key=media->key;
    if (m_key==key) { m_media=media; m_game=media->game; }
    if (m_key!=key) {
        stop();
        m_media=media; m_key=key; m_path=media->path(); m_game=media->game;
        m_identity=QString("%1/%2").arg(media->file.size).arg(media->file.modified.toMSecsSinceEpoch());
        const auto meta=m_index.cache.meta(key);
        m_duration=meta?meta->durationMs:0;
        m_from=0; m_to=m_duration;
        if (media->draft) {
            const auto draft=m_index.drafts.value(m_path);
            m_from=draft.edit.startMs; m_to=draft.edit.endMs; m_position=draft.position;
        }
        m_group.stop();
        emit sourceChanged(); emit rangeChanged(); emit positionChanged(); emit editChanged(); emit marksChanged();
    }
    m_wanted=true;
    // Coalesce changes made in the same event, without a debounce window.
    if (!m_player) QMetaObject::invokeMethod(this,[this,key]{ if (m_wanted && m_key==key) load(); },Qt::QueuedConnection);
}
void Playback::load() {
    if (m_player || m_path.isEmpty() || m_retired.size()>=2 || !m_wanted ||
        !m_window->isVisible() || m_window->visibility()==QWindow::Minimized) return;
    m_player=new ClipPlayer(this,m_audio);
    m_player->useSceneClock(5000);
    m_player->setSpeed(m_speed);
    m_player->setVolume(m_volume/100.);
    m_player->setPresentation(m_box,!m_result);
    connect(m_player,&ClipPlayer::changed,this,&Playback::sync);
    connect(m_player,&ClipPlayer::decoderReleased,this,[this] {
        if (!m_playing && m_page==0) m_recent.clear();
        emit resourcesReleased();
    });
    // Resume at the desired time without displaying the first frame in between.
    m_player->load(m_path,m_position);
}
void Playback::page(int page) {
    if (m_page==page) return;
    endShareRange();
    if (m_page!=0) emit resourcesReleased();
    if (m_page==3) { pause(); flush(); setSpeed(1); stopAnalysis(); m_noise.cancelAll(); }
    m_page=page;
    if (page!=0 && page!=3 && page!=11) { select(nullptr); return; }
    if (page==3 && m_media) {
        select(m_media);
        if (m_ready) { analyze(); syncNoise(); }
    }
    if (page==0) fit(640,360);
}
void Playback::fit(int width,int height) {
    if (width<1 || height<1) return;
    const auto box=QSize(width,height).boundedTo({3840,2160});
    if (m_box==box) return;
    m_box=box;
    if (m_player) m_player->setPresentation(m_box,!m_result);
}
void Playback::sync() {
    if (!m_player) return;
    const auto state=m_player->snapshot();
    if (!state.error.isEmpty()) {
        if (m_error!=state.error) {
            m_error=state.error; m_playing=m_ready=m_playOnLoad=false;
            emit statusChanged();
        }
        return;
    }
    if (!state.loaded || m_deferred) return;
    const bool finalSample=!m_scrub.isNull() && !state.loading;
    if (finalSample) m_scrub={};
    const bool opening=!m_ready, newImage=!state.image.isNull() && (finalSample || state.image.cacheKey()!=m_frame.cacheKey());
    const bool first=m_frame.isNull();
    if (newImage) {
        m_frame=state.image;
        if (!m_result && state.imageMs>=0 && (m_page==3 || (m_page==0 && (state.playing || !m_recent.isEmpty()))) &&
            (m_recent.isEmpty() || std::abs(state.imageMs-m_recent.constLast().first)>=32)) {
            // Keep at most 48 pictures (3.8 MiB) taken from the preview already
            // on its way to Qt. Seeking, screenshots and export still use the
            // precise timestamp and never consume this approximate image.
            m_recent.emplaceBack(state.imageMs,m_frame.scaled(QSize(192,108),Qt::KeepAspectRatio,Qt::FastTransformation));
            if (m_recent.size()>48) m_recent.removeFirst();
        }
        if (m_scrub.isNull()) emit frameChanged();
    }
    if (opening) {
        m_info=state.info; m_duration=m_info.durationMs; m_ready=true; m_error.clear();
        const auto mix=mixForGame(m_config.defaultMix,m_config.gameMixes,m_game);
        m_default=defaultEdit(m_info,mix);
        if (!m_changed || !m_edit.crop.isValid()) {
            m_edit=m_default;
            if (m_media && m_media->draft) {
                const auto draft=m_index.drafts.value(m_path);
                if (validateEdit(m_info,draft.edit).isEmpty()) m_edit=draft.edit;
            }
        }
        if (!m_customRange && !m_shareRange) {
            m_from=m_edit.startMs; m_to=m_edit.endMs;
            if (m_edit.cuts.size()==1 && m_from==0 && m_to==m_duration) {
                m_omit=true; m_from=m_edit.cuts.first().fromMs; m_to=m_edit.cuts.first().toMs;
                m_edit.cuts.clear();
            }
        }
        m_position=std::clamp(m_position,qint64(0),m_duration);
        if (m_page==3) { analyze(); syncNoise(); }
        configurePlayer();
        if (state.positionMs!=std::min(m_position,std::max<qint64>(0,m_duration-1))) m_player->seek(m_position);
        if (m_playOnLoad && m_wanted) { m_playOnLoad=false; toggle(m_result); }
        emit rangeChanged(); emit statusChanged(); emit editChanged(); emit positionChanged();
    } else {
        const bool changed=!state.loading && m_playing!=state.playing;
        if (!state.loading) m_playing=state.playing;
        if (m_position!=state.positionMs && !state.loading) { m_position=state.positionMs; emit positionChanged(); }
        if (changed || (newImage && first)) emit statusChanged();
    }
}
void Playback::setSpeed(double value) {
    if (m_speed==value || (value!=.5 && value!=1. && value!=1.5 && value!=2.)) return;
    m_speed=value;
    if (m_player) m_player->setSpeed(value);
    emit speedChanged();
}
void Playback::setVolume(int volume) {
    m_volume=std::clamp(volume,0,100);
    if (m_player) m_player->setVolume(m_volume/100.);
    emit volumeChanged();
}
void Playback::configurePlayer() {
    if (!m_player || !m_ready) return;
    auto value=edit();
    if (!m_result) { value.startMs=0; value.endMs=m_duration; value.cuts.clear(); }
    m_player->setEdit(value);
    m_player->setPresentation(m_box,!m_result);
}
void Playback::pause(bool keepPreview) {
    finishSeek();
    m_playOnLoad=false;
    if (!m_player || (!m_playing && !m_result)) return;
    m_player->setPlaying(false);
    m_playing=false;
    // Holding the preview also keeps the same crop and decoded image on screen.
    if (m_result && !keepPreview) { m_result=false; configurePlayer(); }
    emit statusChanged();
}
bool Playback::prepareResume() {
    return m_wanted && m_ready && !m_playing && !m_result && !m_deferred && m_player &&
           m_window->isVisible() && m_window->visibility()!=QWindow::Minimized &&
           m_player->prepareResume();
}
void Playback::toggle(bool result) {
    if (!m_wanted) return;
    finishSeek();
    if (m_playing) { pause(result); return; }
    m_result=result;
    if (!m_ready) { m_playOnLoad=true; load(); return; }
    configurePlayer();
    // Preview selects the edit, not a new playhead. The player already handles
    // cuts, positions outside the selection and restarting at the end.
    m_player->setPlaying(true);
    m_playing=true;
    m_window->update(); emit statusChanged();
}
QImage Playback::scrubPreview(qint64 at) const {
    // The closest available sample may come from the recent playhead, a
    // zoomed filmstrip, or a gap crossed while building the global strip.
    QImage chosen;
    const bool detail=m_detailLength>0 && at>=m_detailAt && at<m_detailAt+m_detailLength && !m_detail.thumbnails.isEmpty();
    const auto& cells=detail?m_detail.thumbnails:m_strip.thumbnails;
    const auto span=detail?m_detailLength:m_duration;
    const auto start=detail?m_detailAt:0;
    qint64 best=std::numeric_limits<qint64>::max();
    const auto offer=[&](qint64 time,const QImage& sample) {
        const auto diff=std::abs(time-at);
        if (!sample.isNull() && diff<best) { best=diff; chosen=sample; }
    };
    for (const auto& [time,sample]:m_recent) offer(time,sample);
    const auto nearby=[&](const QMap<qint64,QImage>& map){
        auto it=map.lowerBound(at);
        if (it!=map.end()) offer(it.key(),it.value());
        if (it!=map.begin()) { --it; offer(it.key(),it.value()); }
    };
    nearby(m_strip.previews);
    if (detail) nearby(m_detail.previews);
    if (!cells.isEmpty() && span>0) {
        const auto idx=std::clamp(qRound(double(at-start)*cells.size()/span),0,int(cells.size()-1));
        offer(start+(idx*span)/cells.size(),cells[idx]);
    }
    // The library never starts an analysis. Before a filmstrip exists,
    // do not show an unrelated part of the recording on a long jump.
    if (cells.isEmpty() && best>80) return {};
    return chosen;
}
void Playback::seek(qint64 ms) {
    if (m_result) { m_result=false; configurePlayer(); emit statusChanged(); }
    const auto prior=m_position;
    m_position=std::clamp(ms,qint64(0),m_duration);
    const auto distance=std::abs(m_position-prior);
    bool proposed=false;
    const bool preview=!m_playing && m_ready && m_duration>0 && m_wanted &&
        (m_page==3 || (m_page==0 && !m_recent.isEmpty()));
    const bool rapid=m_jump.isValid() && m_jump.elapsed()<95;
    if (preview && (!m_scrub.isNull() || (rapid && (distance>100 || prior>m_position)))) {
        const auto sample=scrubPreview(m_position);
        proposed=!sample.isNull();
        // A jump outside the recent history must drop a preceding sample too.
        if (sample.cacheKey()!=m_scrub.cacheKey()) { m_scrub=sample; emit frameChanged(); }
    }
    m_jump.start();
    if (m_player && m_ready) {
        // Fast, non-local drags already have an image. Avoid building up
        // discarded GOPs on the GPU. Release submits the final time at once.
        // The timer is the fallback for a stationary pointer or lost release.
        m_deferred=true;
        if (rapid && proposed && (prior>=m_position || distance>100)) m_seekTimer.start();
        else finishSeek();
        // One click on a distant part of the timeline must submit the
        // precise seek immediately. If decoding takes more than one 60 Hz
        // interval, show the nearest existing image while the GPU catches up.
        // Never start a second read, flash a sample on a fast seek, or let a
        // delayed timer touch a new clip or a more recent gesture.
        if (preview && !rapid && distance>160 && m_scrub.isNull() && m_page==3) {
            QTimer::singleShot(17,Qt::PreciseTimer,m_player,[this,at=m_position,player=m_player] {
                if (!m_wanted || m_page!=3 || !m_ready || m_playing || m_deferred || m_position!=at ||
                    !m_scrub.isNull() || m_player!=player || !player->snapshot().loading) return;
                const auto sample=scrubPreview(at);
                if (!sample.isNull()) { m_scrub=sample; emit frameChanged(); }
            });
        }
    }
    emit positionChanged();
}
void Playback::finishSeek() {
    if (!m_deferred) return;
    m_deferred=false; m_seekTimer.stop();
    if (m_player && m_ready) m_player->seek(m_position);
}
void Playback::step(int n) { if (m_player && m_ready) { pause(); m_player->step(n); } }
QVariantMap Playback::info() const {
    return {{"game",m_media?m_media->displayGame:m_game},{"name",m_media?m_media->file.name:QFileInfo(m_path).completeBaseName()},
        {"size",m_media?formatBytes(m_media->file.size):QString()},{"height",m_info.size.height()},{"width",m_info.size.width()},
        {"fps",qRound(m_info.fps)},{"codec",m_info.videoCodec},{"decoder",m_info.decoder},{"audio",m_info.audio.size()},
        {"light",canLighten(m_info)}};
}
}
