#include "clip_edit.h"
#include "core/i18n.h"
#include <QJsonArray>
#include <QSet>
#include <algorithm>
#include <cmath>
namespace clipsapp {
QRect boundedCrop(QRect crop, QSize source) {
    const int width = source.width() & ~1, height = source.height() & ~1;
    if (width < 2 || height < 2) return {};
    const int x = std::clamp(crop.x(), 0, width - 2) & ~1, y = std::clamp(crop.y(), 0, height - 2) & ~1;
    return {x, y, std::clamp(crop.width(), 2, width - x) & ~1, std::clamp(crop.height(), 2, height - y) & ~1};
}
ClipEdit defaultEdit(const ClipInfo& info, const TrackMix& mix) {
    ClipEdit edit; edit.crop = boundedCrop({QPoint(), info.size}, info.size); edit.endMs = info.durationMs;
    for (const auto& track : info.audio) edit.tracks.append({track.stream, track.name, info.mixed ? 1 : std::clamp(mixLevel(mix, track.name), 0.0, 2.0), false});
    return edit;
}
TrackMix editLevels(const ClipEdit& edit) {
    TrackMix levels; for (const auto& track : edit.tracks) if (!track.muted) levels.insert(mixKey(track.name), track.volume);
    return levels;
}
QList<ClipSpan> keptSpans(const ClipEdit& edit) {
    QList<ClipSpan> spans; qint64 from = edit.startMs;
    for (const auto& cut : edit.cuts) { if (cut.fromMs > from) spans.append({from, cut.fromMs}); from = std::max(from, cut.toMs); }
    if (edit.endMs > from || spans.isEmpty()) spans.append({from, std::max(from, edit.endMs)});
    return spans;
}
qint64 keptDuration(const ClipEdit& edit) { qint64 total = 0; for (const auto& span : keptSpans(edit)) total += span.toMs - span.fromMs; return total; }
QJsonObject editToJson(const ClipEdit& edit) {
    QJsonArray tracks;
    for (const auto& track : edit.tracks) { QJsonObject item{{"stream", track.stream}, {"name", track.name}, {"volume", track.volume}, {"muted", track.muted}}; if (track.denoise != TrackDenoise::None) item.insert("denoise", int(track.denoise)); tracks.append(item); }
    QJsonArray cuts; for (const auto& cut : edit.cuts) cuts.append(QJsonArray{double(cut.fromMs), double(cut.toMs)});
    return {{"crop", QJsonArray{edit.crop.x(), edit.crop.y(), edit.crop.width(), edit.crop.height()}}, {"start", double(edit.startMs)}, {"end", double(edit.endMs)}, {"tracks", tracks}, {"separate", edit.separateTracks},
            {"cuts", cuts}};
}
bool editFromJson(const QJsonObject& object, ClipEdit& edit) {
    const auto crop = object.value("crop").toArray(); if (crop.size() != 4 || !object.value("tracks").isArray()) return false;
    ClipEdit read; read.crop = {crop[0].toInt(), crop[1].toInt(), crop[2].toInt(), crop[3].toInt()};
    read.startMs = qint64(object.value("start").toDouble()); read.endMs = qint64(object.value("end").toDouble()); read.separateTracks = object.value("separate").toBool();
    for (const auto& value : object.value("tracks").toArray()) { const auto track = value.toObject(); read.tracks.append({track.value("stream").toInt(-1), track.value("name").toString().left(200), track.value("volume").toDouble(1), track.value("muted").toBool(), TrackDenoise(std::clamp(track.value("denoise").toInt(), 0, 2))}); }
    for (const auto& value : object.value("cuts").toArray()) { const auto cut = value.toArray(); if (cut.size() != 2) return false; read.cuts.append({qint64(cut[0].toDouble()), qint64(cut[1].toDouble())}); }
    edit = read; return true;
}
int audioExportTrackCount(const ClipEdit& edit) {
    return int(std::count_if(edit.tracks.cbegin(), edit.tracks.cend(), [](const auto& track) { return !track.muted; }));
}
bool sameClipEdits(const ClipEdit& left, const ClipEdit& right) {
    if (left.crop != right.crop || left.startMs != right.startMs || left.endMs != right.endMs || left.tracks.size() != right.tracks.size()) return false;
    for (int i = 0; i < left.tracks.size(); ++i) {
        const auto& a = left.tracks[i]; const auto& b = right.tracks[i];
        if (a.stream != b.stream || a.name != b.name || a.muted != b.muted || a.denoise != b.denoise || std::abs(a.volume - b.volume) > 0.000001) return false;
    }
    if (left.cuts != right.cuts) return false;
    return audioExportTrackCount(left) <= 1 || left.separateTracks == right.separateTracks;
}
QString validateEdit(const ClipInfo& info, const ClipEdit& edit) {
    if (info.videoStream < 0 || info.durationMs <= 0 || info.size.isEmpty()) return trText("Ce clip ne contient pas de vidéo exploitable.");
    if (edit.startMs < 0 || edit.endMs > info.durationMs || edit.endMs - edit.startMs < 50) return trText("Choisissez au moins 50 ms entre le début et la fin du clip.");
    if (edit.crop != boundedCrop(edit.crop, info.size)) return trText("Le recadrage doit rester dans l'image, avec des dimensions paires.");
    qint64 last = edit.startMs;
    for (const auto& cut : edit.cuts) {
        if (cut.fromMs < last + 50 || cut.toMs < cut.fromMs + 50 || cut.toMs + 50 > edit.endMs) return trText("Un passage retiré doit durer 50 ms au moins, et laisser autant du clip avant et après lui.");
        last = cut.toMs;
    }
    QSet<int> streams, seen, denoised; for (const auto& track : info.audio) { streams.insert(track.stream); if (track.denoised) denoised.insert(track.stream); }
    for (const auto& track : edit.tracks) {
        if (!streams.contains(track.stream) || seen.contains(track.stream) || !std::isfinite(track.volume) || track.volume < 0 || track.volume > 2)
            return trText("Réglage de piste audio invalide.");
        if (track.denoise != TrackDenoise::None && denoised.contains(track.stream)) return trText("Le bruit de la piste « %1 » a déjà été réduit.").arg(track.name);
        seen.insert(track.stream);
    }
    return {};
}
}
