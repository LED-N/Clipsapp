#pragma once
#include "core/track_mix.h"
#include <QJsonObject>
#include <QList>
#include <QRect>
#include <QString>
namespace clipsapp {
// What an export writes in the comment of its file, and what tells the reader the sound was mixed.
inline constexpr char mixedMark[] = "Mixé par Clipsapp";
// What a clip compressed to save room says of itself: it is not offered the same compression twice.
inline constexpr char compressedMark[] = "Compressé par Clipsapp";
// Followed, in that comment, by the ranks of the audio tracks whose noise was already reduced: it is reduced once only.
inline constexpr char denoisedMark[] = "Bruit réduit sur les pistes ";
struct ClipAudioInfo { int stream = -1; QString name; QString codec; bool denoised = false; };
struct ClipInfo {
    QString path, decoder;
    QSize size;
    qint64 durationMs = 0;
    double fps = 30;
    int videoStream = -1;
    QList<ClipAudioInfo> audio;
    qint64 videoBitrate = 0;
    // What the video spends over its two busiest seconds, from the sizes its index lists; 0 without them.
    // An encoding of this video never needs more: past it, bits only copy the flaws of the original.
    qint64 videoPeakBitrate = 0;
    QString videoCodec;
    // Written by an export of the application: its sound already carries the levels that were chosen.
    bool mixed = false;
    // Written by the compressor of the application, to save room.
    bool compressed = false;
    // When each picture a copy of the video can start on is shown, in µs from the start of the clip,
    // as the index of the file lists them (one every 2 s in a clip of the replay). Empty without an index.
    QList<qint64> keyframesUs;
    // The browser share can remux an unedited 8-bit 4:2:0 AVC recording.
    bool browserAvc = false;
};
// How far the noise of a track is reduced: one level at a time, never one over the other.
enum class TrackDenoise { None, Normal, Strong };
struct TrackEdit { int stream = -1; QString name; double volume = 1; bool muted = false; TrackDenoise denoise = TrackDenoise::None; };
// A passage left out of the result, in ms from the start of the clip: from "fromMs" up to "toMs", not included.
struct ClipCut { qint64 fromMs = 0, toMs = 0; bool operator==(const ClipCut& other) const { return fromMs == other.fromMs && toMs == other.toMs; } };
// A passage that is kept, written the same way.
using ClipSpan = ClipCut;
struct ClipEdit {
    QRect crop;
    qint64 startMs = 0, endMs = 0;
    QList<TrackEdit> tracks;
    bool separateTracks = false;
    // Passages removed between the start and the end: in order, 50 ms at least each, and as far from each
    // other and from both ends. What is left of the clip is played and exported end to end.
    QList<ClipCut> cuts;
};
// What is kept of the clip, in order: one span without cuts.
QList<ClipSpan> keptSpans(const ClipEdit& edit);
// How long the result lasts.
qint64 keptDuration(const ClipEdit& edit);
// An edit as it is kept from one launch to the next, and read back. A reading that fails leaves "edit" as it was.
QJsonObject editToJson(const ClipEdit& edit);
bool editFromJson(const QJsonObject& object, ClipEdit& edit);
QRect boundedCrop(QRect requested, QSize source);
// The clip as it is, each track at its usual level. A clip that was already mixed is left as it sounds.
ClipEdit defaultEdit(const ClipInfo& info, const TrackMix& mix = {});
// The levels an edit gives to the tracks it keeps audible, for the mix to learn from.
TrackMix editLevels(const ClipEdit& edit);
QString validateEdit(const ClipInfo& info, const ClipEdit& edit);
int audioExportTrackCount(const ClipEdit& edit);
bool sameClipEdits(const ClipEdit& left, const ClipEdit& right);
}
