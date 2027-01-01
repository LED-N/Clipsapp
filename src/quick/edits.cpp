#include "playback.h"
#include "core/i18n.h"
#include <algorithm>

namespace clipsapp::quick {
ClipEdit Playback::edit() const {
    ClipEdit result=m_edit;
    if (m_omit) {
        result.startMs=0; result.endMs=m_duration;
        result.cuts.append({m_from,m_to});
        std::sort(result.cuts.begin(),result.cuts.end(),[](ClipCut a,ClipCut b){return a.fromMs<b.fromMs;});
        QList<ClipCut> merged;
        for (const auto& cut : std::as_const(result.cuts)) {
            if (merged.isEmpty() || cut.fromMs>=merged.last().toMs+50) merged.append(cut);
            else merged.last().toMs=std::max(merged.last().toMs,cut.toMs);
        }
        result.cuts=merged;
    } else {
        result.startMs=m_from; result.endMs=m_to;
        result.cuts.removeIf([this](const ClipCut& cut){ return cut.fromMs<m_from+50 || cut.toMs+50>m_to; });
    }
    return result;
}
qint64 Playback::length() const {
    if (!m_ready) return std::max<qint64>(0,m_to-m_from);
    return keptDuration(edit());
}
QVariantMap Playback::editing() const {
    const auto value=edit();
    QVariantList tracks,cuts;
    for (const auto& track : value.tracks) {
        const auto info=std::find_if(m_info.audio.cbegin(),m_info.audio.cend(),[&](const auto& a){return a.stream==track.stream;});
        tracks.append(QVariantMap{{"name",track.name},{"stream",track.stream},{"volume",qRound(track.volume*100)},{"muted",track.muted},
            {"denoise",int(track.denoise)},{"pending",int(m_noise.pending(track.stream))},{"clean",info!=m_info.audio.cend() && info->denoised}});
    }
    for (const auto& cut : value.cuts) cuts.append(QVariantMap{{"begin",cut.fromMs},{"end",cut.toMs}});
    const auto crop=value.crop;
    return {{"reducing",m_noise.busy()},{"tracks",tracks},{"cuts",cuts},{"separate",value.separateTracks},{"x",crop.x()},{"y",crop.y()},
        {"width",crop.width()},{"height",crop.height()},{"undo",!m_undo.isEmpty()},{"redo",!m_redo.isEmpty()},
        {"cropped",crop!=m_default.crop},{"modified",!sameClipEdits(value,m_default)}};
}
void Playback::settle() { m_group.stop(); }
void Playback::remember(Operation state) {
    m_undo.append(std::move(state));
    if (m_undo.size()>200) m_undo.removeFirst();
    m_redo.clear();
}
void Playback::note() {
    if (!m_group.isActive()) remember(current());
    m_group.start();
}
void Playback::modified() {
    m_changed=true;
    if (m_page==3) { m_dirty=true; m_draftTimer.start(); }
    configurePlayer();
    emit editChanged(); emit rangeChanged();
}
// The Discord copy uses the same decoder, but its handles must not edit
// the draft, invalidate redo or add entries to the editor undo stack.
void Playback::shareRange(qint64 from,qint64 to) {
    if (!m_ready || m_page!=11 || m_duration<(m_omit?150:50)) return;
    if (!m_shareRange) m_shareRange=ShareRange{m_from,m_to,m_position};
    const qint64 edge=m_omit?50:0;
    m_from=std::clamp(from,edge,m_duration-edge-50);
    m_to=std::clamp(to,m_from+50,m_duration-edge);
    configurePlayer();
    emit editChanged(); emit rangeChanged();
}
void Playback::endShareRange() {
    if (!m_shareRange) return;
    const auto saved=*m_shareRange;
    m_shareRange.reset();
    pause();
    m_from=saved.from; m_to=saved.to;
    configurePlayer();
    if (m_ready) seek(saved.position);
    else { m_position=saved.position; emit positionChanged(); }
    emit editChanged(); emit rangeChanged();
}
void Playback::range(qint64 from,qint64 to) {
    if (m_page==11) { shareRange(from,to); return; }
    if (m_duration<50 || (m_omit && m_duration<150)) return;
    const qint64 lower=m_omit?50:0, upper=m_duration-lower;
    from=std::clamp(from,lower,upper-50);
    to=std::clamp(to,from+50,upper);
    if (m_from==from && m_to==to) return;
    note();
    m_from=from; m_to=to; m_customRange=true;
    modified();
}
void Playback::around(qint64 at,qint64 span) {
    const qint64 edge=m_omit?50:0;
    const auto start=std::max(edge,std::min(at-span/2,m_duration-span-edge));
    settle(); range(start,start+span); settle(); seek(at);
}
void Playback::setOmit(bool omit) {
    if (omit==m_omit || !m_ready || m_duration<150) return;
    settle(); note();
    m_omit=omit; m_customRange=true;
    if (m_omit) {
        if (m_from==0 && m_to==m_duration) { m_from=m_duration/3; m_to=2*m_duration/3; }
        m_from=std::clamp<qint64>(m_from,50,m_duration-100);
        m_to=std::clamp(m_to,m_from+50,m_duration-50);
    }
    modified(); settle();
}
void Playback::commitCut() {
    if (!m_ready || !m_omit) return;
    settle(); note();
    m_edit=edit();
    m_omit=false; m_from=0; m_to=m_duration;
    modified(); settle();
}
void Playback::removeCut(int row) {
    if (!m_ready) return;
    auto value=edit();
    if (row<0 || row>=value.cuts.size()) return;
    settle(); note(); value.cuts.removeAt(row);
    m_edit=value; m_omit=false;
    m_from=value.startMs; m_to=value.endMs;
    modified(); settle();
}
void Playback::syncNoise() {
    for (const auto& track : m_edit.tracks) {
        const auto mode=track.denoise;
        if (mode!=TrackDenoise::None && !denoisedTrackReady(m_path,track.stream,mode)
            && m_noise.pending(track.stream)!=mode) m_noise.request(m_info,track.stream,mode);
    }
    emit editChanged();
}
void Playback::setTrack(int row,const QString& key,const QVariant& value) {
    if (!m_ready || row<0 || row>=m_edit.tracks.size()) return;
    auto next=m_edit;
    auto& track=next.tracks[row];
    if (key=="volume") track.volume=std::clamp(value.toDouble()/100.,0.,2.);
    else if (key=="muted") track.muted=value.toBool();
    else if (key=="cancel") { m_noise.cancel(track.stream); emit editChanged(); return; }
    else if (key=="denoise") {
        const auto mode=static_cast<TrackDenoise>(std::clamp(value.toInt(),0,2));
        m_noise.cancel(track.stream);
        if (mode!=TrackDenoise::None && !denoisedTrackReady(m_path,track.stream,mode)) {
            m_noise.request(m_info,track.stream,mode);
            emit editChanged(); return;
        }
        track.denoise=mode;
    }
    else if (key=="name" && !value.toString().trimmed().isEmpty()) track.name=value.toString().trimmed().left(60);
    else if (key=="remove") { m_noise.cancel(track.stream); next.tracks.removeAt(row); }
    else if (key=="move") next.tracks.move(row,std::clamp(value.toInt(),0,int(next.tracks.size())-1));
    else return;
    const auto problem=validateEdit(m_info,next);
    if (!problem.isEmpty()) { emit failed(problem); return; }
    if (key!="volume") settle();
    note(); m_edit=next; modified();
    if (key!="volume") settle();
}
void Playback::separate(bool separate) {
    if (m_edit.separateTracks==separate) return;
    settle(); note(); m_edit.separateTracks=separate; modified(); settle();
}
void Playback::setCrop(double x,double y,double width,double height) {
    if (!m_ready) return;
    const auto crop=boundedCrop(QRect(qRound(x),qRound(y),qRound(width),qRound(height)),m_info.size);
    if (m_edit.crop==crop) return;
    note(); m_edit.crop=crop; modified();
}
void Playback::reset() {
    if (!m_ready) return;
    settle(); note(); apply({m_default,0,m_duration,false}); settle();
}
void Playback::apply(const Snapshot& snapshot) {
    m_noise.cancelAll();
    m_edit=snapshot.edit; m_from=snapshot.from; m_to=snapshot.to; m_omit=snapshot.omit;
    m_customRange=true;
    syncNoise(); modified();
}
void Playback::restore(QList<Operation>& from,QList<Operation>& to) {
    if (from.isEmpty()) return;
    settle();
    if (auto* mark=std::get_if<Bookmark>(&from.last())) {
        if (!exchangeMark(*mark)) return;
        to.append(from.takeLast());
        notifyMarks();
    } else {
        to.append(current());
        apply(std::get<Snapshot>(from.takeLast()));
    }
}
void Playback::undo() { restore(m_undo,m_redo); }
void Playback::redo() { restore(m_redo,m_undo); }
void Playback::flush() {
    m_draftTimer.stop();
    if (m_shareRange || m_path.isEmpty() || !m_ready || (!m_dirty && !m_index.drafts.contains(m_path))) return;
    const auto previous=m_index.drafts.value(m_path);
    const bool present=m_index.drafts.contains(m_path);
    if (!m_dirty) {
        if (previous.position==m_position) return;
        m_index.drafts[m_path].position=m_position;
    } else if (sameClipEdits(edit(),m_default)) m_index.drafts.remove(m_path);
    else m_index.drafts[m_path]={m_identity,edit(),m_position};
    if (!m_index.saveDrafts()) {
        if (present) m_index.drafts[m_path]=previous; else m_index.drafts.remove(m_path);
        emit failed(trText("Brouillon non enregistré. Vérifiez le disque."));
        return;
    }
    m_dirty=false;
    if (present!=m_index.drafts.contains(m_path)) emit metadataChanged(m_path);
}
// A bookmark is a separate reversible operation. Renaming one should not
// restart the decoder, cancel denoising or mark the video cut as modified.
bool Playback::exchangeMark(Bookmark& state) {
    if (m_path.isEmpty()) return false;
    auto& list=m_index.marks[m_path];
    const auto at=state.at;
    std::optional<QString> previous;
    if (list.contains(at)) previous=list.value(at);
    if (previous==state.label) return false;
    if (list.size()>=200 && !previous) { emit failed(trText("Le clip contient déjà 200 signets.")); return false; }
    const auto assign=[&](const std::optional<QString>& label) {
        if (label) list.insert(at,*label);
        else list.remove(at);
    };
    assign(state.label);
    if (!m_index.saveMarks()) {
        assign(previous);
        emit failed(trText("Signet non enregistré. Vérifiez le disque."));
        return false;
    }
    state.label=std::move(previous);
    return true;
}
void Playback::notifyMarks() {
    emit editChanged(); emit marksChanged(); emit metadataChanged(m_path);
}
void Playback::changeMark(Bookmark desired) {
    if (!exchangeMark(desired)) return;
    settle();
    remember(std::move(desired));
    notifyMarks();
}
void Playback::mark(qint64 at,const QString& label) {
    if (m_path.isEmpty() || m_duration<=0) return;
    at=std::clamp(at,qint64(0),m_duration);
    const auto text=label.trimmed().left(100);
    if (m_index.marks.value(m_path).contains(at) && text.isEmpty()) return;
    changeMark({at,text});
}
void Playback::label(qint64 at,const QString& name) {
    if (m_index.marks.value(m_path).contains(at)) changeMark({at,name.trimmed().left(100)});
}
void Playback::removeMark(qint64 at) { changeMark({at,std::nullopt}); }
}
