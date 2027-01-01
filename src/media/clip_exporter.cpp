#include "clip_exporter.h"
#include "core/i18n.h"
#include "clip_reader.h"
#include "ffmpeg_process.h"
#include "track_denoise.h"
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <algorithm>
#include <cmath>
namespace clipsapp {
namespace {
// To the microsecond: a copy starts exactly on the time of a picture, never a hair before it.
QString preciseSeconds(qint64 us) { return QString::number(us / 1000000.0, 'f', 6); }
// The picture comes out as it went in: neither cropped nor framed.
bool pictureUntouched(const ClipInfo& info, const ClipEdit& edit) { return edit.crop == QRect(QPoint(), info.size); }
bool canCopyVideo(const ClipInfo& info, const ClipEdit& edit) {
    return QStringList{"h264", "hevc", "av1"}.contains(info.videoCodec) && edit.startMs == 0 && edit.endMs == info.durationMs && edit.cuts.isEmpty() && pictureUntouched(info, edit);
}
// The passages kept, as the parts an export writes.
QList<ExportPart> chosenParts(const ClipEdit& edit) { QList<ExportPart> parts; for (const auto& span : keptSpans(edit)) parts.append({span.fromMs * 1000, span.toMs * 1000}); return parts; }
qint64 partsLength(const QList<ExportPart>& parts) { qint64 total = 0; for (const auto& part : parts) total += part.endUs - part.startUs; return total; }
QSize sizedOutput(const QSize& crop, qint64 videoBitrate, double fps, const QString& codec) {
    const double density = codec == "h264" ? 0.045 : 0.03;
    const double pixels = videoBitrate / (std::max(1.0, fps) * density);
    const double scale = std::min(1.0, std::sqrt(pixels / (double(crop.width()) * crop.height())));
    return {std::max(2, int(crop.width() * scale) & ~1), std::max(2, int(crop.height() * scale) & ~1)};
}
}
QString ClipExportOptions::suffix() const {
    switch (kind) {
    case Kind::Video: return QStringLiteral("mp4");
    case Kind::Gif: return QStringLiteral("gif");
    case Kind::Sound:
        switch (audioFormat) {
        case AudioFormat::M4a: return QStringLiteral("m4a");
        case AudioFormat::Mp3: return QStringLiteral("mp3");
        case AudioFormat::Wav: return QStringLiteral("wav");
        }
    }
    return {};
}
SizedExportPlan planSizedExport(const ClipInfo& info, const ClipEdit& edit, qint64 sourceBytes, const ClipExportOptions& options) {
    SizedExportPlan plan; plan.outputSize = edit.crop.size();
    const double duration = std::max(0.05, keptDuration(edit) / 1000.0);
    const qint64 totalRate = qint64((options.maxBytes * 0.985 - 16384) * 8 / duration);
    if (totalRate < 1000000) plan.audioBitrate = 128000;
    if (totalRate < 240000) plan.audioBitrate = 64000;
    const qint64 audio = audioExportTrackCount(edit) ? plan.audioBitrate : 0;
    plan.videoBitrate = totalRate - audio; plan.feasible = plan.videoBitrate >= 48000;
    plan.copyVideo = options.tryCopyVideo && canCopyVideo(info, edit) && sourceBytes <= options.maxBytes;
    if (plan.copyVideo) { plan.estimatedBytes = sourceBytes; return plan; }
    if (options.autoResize && plan.feasible) plan.outputSize = sizedOutput(edit.crop.size(), plan.videoBitrate, info.fps, options.codec);
    plan.estimatedBytes = qint64((plan.videoBitrate + audio) * duration / 8) + 16384;
    return plan;
}
bool canLighten(const ClipInfo& info) { return info.videoCodec == QLatin1String("h264") || info.videoCodec == QLatin1String("hevc"); }
qint64 videoCeiling(const ClipInfo& info, const ClipEdit& edit, qint64 sourceBytes) {
    const qint64 average = info.videoBitrate > 0 ? info.videoBitrate : sourceBytes * 8000 / std::max<qint64>(1, info.durationMs);
    // Without the sizes of the index, half as much again as the average: what a busy passage takes over a calm one.
    const qint64 busiest = info.videoPeakBitrate > 0 ? std::max(info.videoPeakBitrate, average) : average * 3 / 2;
    const double kept = double(edit.crop.width()) * edit.crop.height() / std::max(1.0, double(info.size.width()) * info.size.height());
    return std::max<qint64>(250000, qint64(busiest * std::pow(std::clamp(kept, 0.0, 1.0), 0.75)));
}
EditorExportPlan planEditorExport(const ClipInfo& info, const ClipEdit& edit, bool exactStart, bool lighten) {
    EditorExportPlan plan; plan.parts = chosenParts(edit);
    // Within half a picture, the start is on it.
    const qint64 tolerance = qint64(500000 / std::max(1.0, info.fps));
    if (QStringList{"h264", "hevc", "av1"}.contains(info.videoCodec) && pictureUntouched(info, edit)) {
        // Each part starts on the picture a copy can start on, at or before the one chosen. A part that would
        // then start inside the one before it is written with it: the passage between them cannot be removed.
        QList<ExportPart> copied; bool all = true, moves = false; int kept = 0;
        for (const auto& part : std::as_const(plan.parts)) {
            qint64 start = 0;
            if (part.startUs > 0) {
                qint64 key = -1; for (const auto time : info.keyframesUs) if (time >= 0 && time <= part.startUs + tolerance) key = std::max(key, time);
                if (key < 0) { all = false; break; }
                moves |= part.startUs - key > tolerance; start = key;
            }
            if (!copied.isEmpty() && start <= copied.last().endUs) { copied.last().endUs = part.endUs; ++kept; } else copied.append({start, part.endUs});
        }
        if (all) {
            plan.startMoves = moves;
            if (!moves || !exactStart) { plan.copyVideo = true; plan.extraUs = partsLength(copied) - partsLength(plan.parts); plan.cutsKept = kept; plan.parts = copied; }
        }
    }
    // Lightened, the video is encoded again whatever a copy could do: from the chosen frames, then.
    if (lighten) { plan.copyVideo = false; plan.startMoves = false; plan.extraUs = 0; plan.cutsKept = 0; plan.parts = chosenParts(edit); }
    plan.startUs = plan.parts.first().startUs;
    // The sound of several parts encoded as one goes through the filters with the picture.
    if (!plan.copyVideo && plan.parts.size() > 1) return plan;
    // A track left as it sounds is copied, unless it is mixed with others. Copied, it starts where the file is
    // sought, on the picture at or before the start: from anywhere else it would carry the seconds before the
    // start, hidden only from the players that read the whole MP4 (not every one does, Discord's included).
    const bool onPicture = std::all_of(plan.parts.cbegin(), plan.parts.cend(), [&](const ExportPart& part) {
        return part.startUs <= 0 || std::any_of(info.keyframesUs.cbegin(), info.keyframesUs.cend(), [&](qint64 time) { return std::abs(time - part.startUs) <= tolerance; }); });
    if (!onPicture) return plan;
    int audible = 0; for (const auto& track : edit.tracks) if (!track.muted) ++audible;
    for (const auto& track : edit.tracks) {
        if (track.muted || track.denoise != TrackDenoise::None || std::abs(track.volume - 1) > 0.000001 || (!edit.separateTracks && audible > 1)) continue;
        for (const auto& audio : info.audio) if (audio.stream == track.stream && audio.codec == QLatin1String("aac")) plan.copiedTracks.append(track.stream);
    }
    return plan;
}
QStringList qualityEncoders(const QString& videoCodec) {
    const QStringList h264{"h264_nvenc", "h264_amf", "h264_qsv", "h264_mf", "libopenh264"}, hevc{"hevc_nvenc", "hevc_amf", "hevc_qsv", "hevc_mf"};
    if (videoCodec == QLatin1String("hevc")) return hevc + h264;
    if (videoCodec == QLatin1String("av1")) return QStringList{"av1_nvenc", "av1_amf", "av1_qsv"} + hevc + h264;
    return h264;
}
ClipExporter::ClipExporter(QObject* parent, QString executable) : QObject(parent), m_executable(std::move(executable)) {
    if (m_executable.isEmpty()) m_executable = ffmpegExecutable();
    watchFfmpeg(m_process, this, m_log, m_progress, [this](qint64 elapsed) {
        const qint64 length = this->length();
        // A copy in several parts counts those already written; joining them is the last hundredth.
        const qint64 at = m_copyVideo && m_parts.size() > 1 ? (m_joining ? length : m_doneUs + elapsed) : elapsed;
        const int value = int(std::clamp<qint64>(at / std::max<qint64>(1, length / 100), 0, 99));
        emit progress(m_pass == 1 ? value / 2 : m_pass == 2 ? 50 + value / 2 : value);
        // A lightening that gains too little is not carried to its end: once a fifth of the clip is written
        // (four seconds at least), a file heading for more than 85 % of the plain copy is given up for that copy.
        if (m_running && m_lighten && m_plainCopy && !m_gaveUp && m_plainBytes > 0 && elapsed >= std::max<qint64>(4000000, length / 5) && elapsed < length
            && m_written * (double(length) / elapsed) > 0.85 * m_plainBytes) { m_gaveUp = true; m_process.kill(); }
    }, [this](qint64 bytes) { m_written = bytes; });
    connect(&m_process, &QProcess::finished, this, &ClipExporter::finish);
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || !m_running) return;
        m_running = false; release(); emit failed(trText("Impossible de démarrer l'export : ") + m_process.errorString());
    });
}
ClipExporter::~ClipExporter() { if (m_running) { m_cancelled = true; m_process.kill(); m_process.waitForFinished(3000); } }
void ClipExporter::release() { m_temporary.reset(); m_passDirectory.reset(); m_partDirectory.reset(); }
qint64 ClipExporter::length() const { return std::max<qint64>(1, partsLength(m_parts)); }
bool ClipExporter::start(const ClipInfo& info, const ClipEdit& edit, const QString& destination, QString& error, QStringList encoders, ClipExportOptions options) {
    if (m_running) { error = trText("Un export est déjà en cours."); return false; }
    error = validateEdit(info, edit); if (!error.isEmpty()) return false;
    if (options.maxBytes < 0 || (options.maxBytes && options.maxBytes < 65536) || !QStringList{"h264", "hevc", "av1"}.contains(options.codec)) { error = trText("Plafond ou format de compression invalide."); return false; }
    const QFileInfo source(info.path), target(destination);
    if (!source.isFile()) { error = trText("Le clip d'origine n'est plus disponible."); return false; }
    if (target.absoluteFilePath().compare(source.absoluteFilePath(), Qt::CaseInsensitive) == 0 || target.exists()) {
        error = trText("Choisissez un nouveau nom de fichier pour l'export."); return false;
    }
    using Kind = ClipExportOptions::Kind;
    const auto suffix = options.suffix();
    if (suffix.isEmpty()) { error = trText("Format d’export invalide."); return false; }
    if (target.suffix().compare(suffix, Qt::CaseInsensitive) || !QDir(target.absolutePath()).exists()) {
        error = trText("Choisissez un fichier %1 dans un dossier existant.").arg(suffix.toUpper()); return false;
    }
    if (options.kind == Kind::Sound && audioExportTrackCount(edit) == 0) { error = trText("Aucune piste de ce clip n'est audible : il n'y a pas de son à exporter."); return false; }
    for (const auto& track : edit.tracks) if (!track.muted && track.denoise != TrackDenoise::None && !denoisedTrackReady(info.path, track.stream, track.denoise)) { error = trText("La réduction du bruit de la piste « %1 » n'est pas prête. Attendez sa fin, ou appliquez-la de nouveau.").arg(track.name); return false; }
    // Audio and GIF exports have no video budget or fallback video encoders.
    if (options.kind != Kind::Video) {
        options.maxBytes = 0;
        options.highQuality = options.keepQuality = options.lighten = false;
        encoders.clear();
    }
    if (m_executable.isEmpty() || !QFileInfo(m_executable).isExecutable() || (options.kind == Kind::Video && encoders.isEmpty())) { error = trText("Le moteur d'export FFmpeg est indisponible."); return false; }
    m_temporary = std::make_unique<QTemporaryFile>(QDir(target.absolutePath()).filePath(".clipsapp-export-XXXXXX." + suffix + ".part"));
    if (!m_temporary->open()) { error = m_temporary->errorString(); m_temporary.reset(); return false; }
    m_temporary->close(); m_info = info; m_edit = edit; m_destination = target.absoluteFilePath(); m_encoders = std::move(encoders);
    m_options = std::move(options); m_pass = 0; m_passDirectory.reset(); m_partDirectory.reset(); m_sizeAttempts = 0; m_encoder.clear(); m_copyVideo = false; m_outputSize = edit.crop.size();
    m_audioBitrate = 192000; m_parts = chosenParts(edit); m_part = 0; m_joining = false; m_doneUs = 0; m_copiedTracks.clear();
    // The sound of a GIF is not written; a sound alone is one track, whatever the clip keeps apart.
    if (m_options.kind != Kind::Video) { m_edit.separateTracks = false; m_audioBitrate = 256000; }
    m_lighten = m_plainCopy = m_gaveUp = false; m_written = 0; m_plainBytes = 0; m_allEncoders = m_encoders; m_ceiling = videoCeiling(info, edit, source.size());
    m_videoBitrate = m_options.highQuality ? std::max<qint64>(20000000, info.videoBitrate) : 20000000;
    if (m_options.highQuality && m_options.tryCopyVideo && canCopyVideo(info, edit)) m_copyVideo = true;
    if (m_options.maxBytes) {
        const auto plan = planSizedExport(info, edit, source.size(), m_options);
        m_audioBitrate = plan.audioBitrate;
        // A short edit from a large source need not fill the entire hosting quota.
        m_videoBitrate = m_options.publicCopy ? std::min(plan.videoBitrate, m_ceiling) : plan.videoBitrate;
        if (!plan.feasible) { release(); error = trText("Ce plafond est trop bas pour la durée du clip. Augmentez-le ou réduisez la sélection."); return false; }
        m_edit.separateTracks = false;
        m_copyVideo = plan.copyVideo;
        m_passDirectory = std::make_unique<QTemporaryDir>(QDir(target.absolutePath()).filePath(".clipsapp-pass-XXXXXX"));
        if (!m_passDirectory->isValid()) { release(); error = trText("Impossible de préparer l'analyse de compression."); return false; }
    }
    if (m_options.keepQuality && !m_options.maxBytes) {
        const auto plan = planEditorExport(info, edit, m_options.exactStart);
        m_copyVideo = plan.copyVideo; m_parts = plan.parts; m_copiedTracks = plan.copiedTracks;
        // Some recorders reorder their pictures so that the index cannot say exactly when each group starts: the
        // file is read there first. Where a copy would not start cleanly, the video is encoded from the chosen frames.
        if (m_copyVideo) for (const auto& part : std::as_const(m_parts)) if (part.startUs > 0 && !copyStartsCleanly(info.path, part.startUs)) { m_copyVideo = false; m_parts = chosenParts(edit); m_copiedTracks.clear(); break; }
        // Encoded again, the video holds a quality the eye cannot tell from the original, and never spends less than it.
        m_videoBitrate = std::max<qint64>(20000000, info.videoBitrate); m_audioBitrate = 256000;
        if (m_options.lighten && canLighten(info)) {
            // What the export does without it is kept, to fall back on, with what its video would weigh.
            m_lighten = true; m_plainCopy = m_copyVideo; m_plainParts = m_parts; m_plainTracks = m_copiedTracks;
            const qint64 average = info.videoBitrate > 0 ? info.videoBitrate : source.size() * 8000 / std::max<qint64>(1, info.durationMs);
            m_plainBytes = average / 8 * partsLength(m_plainParts) / 1000000;
            const auto light = planEditorExport(info, edit, true, true); m_copyVideo = false; m_parts = light.parts; m_copiedTracks = light.copiedTracks;
            // An encoder without a constant quality, the processor's, aims at six tenths of the ceiling.
            m_videoBitrate = std::max<qint64>(150000, m_ceiling * 6 / 10);
        }
    } else if (m_copyVideo && info.audio.size() == 1 && info.audio.first().codec == "aac" && edit.tracks.size() == 1 && !edit.tracks.first().muted && edit.tracks.first().denoise == TrackDenoise::None && std::abs(edit.tracks.first().volume - 1) < 0.000001)
        m_copiedTracks = {edit.tracks.first().stream};
    m_cancelled = false; m_running = true; launch(); return true;
}
QStringList ClipExporter::trackNames() const {
    QStringList copied, filtered;
    for (const auto& track : m_edit.tracks) if (!track.muted) (m_copiedTracks.contains(track.stream) ? copied : filtered).append(track.name);
    if (!m_edit.separateTracks && !filtered.isEmpty()) return copied + QStringList{filtered.size() == 1 ? filtered.first() : trText("Mixage")};
    return copied + filtered;
}
// What the file says of itself: that its sound was mixed here and, by their rank, the tracks already rid of their noise.
QString ClipExporter::fileComment() const {
    const auto reduced = [this](const TrackEdit& track) {
        if (track.denoise != TrackDenoise::None) return true;
        return std::any_of(m_info.audio.cbegin(), m_info.audio.cend(), [&](const ClipAudioInfo& audio) { return audio.stream == track.stream && audio.denoised; });
    };
    QStringList ranks; int rank = 0; bool mixed = false, mixReduced = false;
    for (const auto& track : m_edit.tracks) if (!track.muted && m_copiedTracks.contains(track.stream)) { if (reduced(track)) ranks.append(QString::number(rank)); ++rank; }
    for (const auto& track : m_edit.tracks) {
        if (track.muted || m_copiedTracks.contains(track.stream)) continue;
        if (m_edit.separateTracks) { if (reduced(track)) ranks.append(QString::number(rank)); ++rank; } else { mixed = true; mixReduced |= reduced(track); }
    }
    if (mixed && mixReduced) ranks.append(QString::number(rank));
    return QString::fromUtf8(mixedMark) + (ranks.isEmpty() ? QString() : QStringLiteral(" · ") + QString::fromUtf8(denoisedMark) + ranks.join(QLatin1Char(',')));
}
QStringList ClipExporter::arguments(const QString& encoder) const {
    using Kind = ClipExportOptions::Kind; const auto kind = m_options.kind;
    QStringList args{"-nostdin", "-hide_banner", "-loglevel", "error", "-y", "-threads", "2", "-filter_complex_threads", "1", "-protocol_whitelist", "file,pipe"};
    // What is read: the one part there is, or the part being copied; or, for an encoding of several parts,
    // each of them sought on its own and joined end to end by the filters.
    const bool pieces = m_copyVideo && m_parts.size() > 1;
    const QList<ExportPart> inputs = pieces || m_parts.size() < 2 ? QList<ExportPart>{{m_startUs, m_endUs}} : m_parts;
    const bool joined = inputs.size() > 1;
    const qint64 durationUs = partsLength(inputs);
    if (!joined) { if (m_startUs > 0) args << "-ss" << preciseSeconds(m_startUs); args << "-i" << m_info.path; }
    else for (const auto& part : inputs) { if (part.startUs > 0) args << "-ss" << preciseSeconds(part.startUs); args << "-t" << preciseSeconds(part.endUs - part.startUs) << "-i" << m_info.path; }
    const bool picture = !m_copyVideo && kind != Kind::Sound, sound = m_pass != 1 && kind != Kind::Gif;
    // The audio streams written, in the order of the tracks: each one copied from the original, or out of the filters.
    struct Output { bool copy = false; QString source, name; };
    QList<Output> outputs; QList<TrackEdit> filteredTracks;
    for (const auto& track : m_edit.tracks) {
        if (track.muted || !sound) continue;
        if (m_copiedTracks.contains(track.stream) && !joined) outputs.append({true, QString("0:%1").arg(track.stream), track.name}); else filteredTracks.append(track);
    }
    // A track whose noise is reduced is read from its cleaned sound, over the same parts as the clip.
    QHash<int, int> cleanedInputs; int nextInput = int(inputs.size());
    for (int track = 0; track < filteredTracks.size(); ++track) {
        if (filteredTracks[track].denoise == TrackDenoise::None) continue;
        cleanedInputs.insert(track, nextInput); nextInput += int(inputs.size());
        for (const auto& part : inputs) { if (part.startUs > 0) args << "-ss" << preciseSeconds(part.startUs); if (joined) args << "-t" << preciseSeconds(part.endUs - part.startUs); args << "-i" << denoisedTrackPath(m_info.path, filteredTracks[track].stream, filteredTracks[track].denoise); }
    }
    QStringList graph; QString pictureSource = QString("[0:%1]").arg(m_info.videoStream);
    if (joined) {
        // Every part brings its picture and each of its tracks; they come out end to end, kept together at each join.
        QString sources;
        for (int part = 0; part < inputs.size(); ++part) {
            if (picture) sources += QString("[%1:%2]").arg(part).arg(m_info.videoStream);
            for (int track = 0; track < filteredTracks.size(); ++track) {
                const QString read = cleanedInputs.contains(track) ? QString("%1:0").arg(cleanedInputs[track] + part) : QString("%1:%2").arg(part).arg(filteredTracks[track].stream);
                graph.append(QString("[%1]aresample=48000:async=1:first_pts=0,aformat=channel_layouts=stereo,atrim=duration=%2[s%3x%4]")
                    .arg(read, preciseSeconds(inputs[part].endUs - inputs[part].startUs)).arg(part).arg(track));
                sources += QString("[s%1x%2]").arg(part).arg(track);
            }
        }
        QString results; if (picture) results += QStringLiteral("[vj]"); for (int track = 0; track < filteredTracks.size(); ++track) results += QString("[j%1]").arg(track);
        if (!results.isEmpty()) graph.append(sources + QString("concat=n=%1:v=%2:a=%3").arg(inputs.size()).arg(picture ? 1 : 0).arg(filteredTracks.size()) + results);
        pictureSource = QStringLiteral("[vj]");
    }
    if (picture) {
        // The picture as it is exported: cropped, then at the size of the export.
        const auto framed = [this](const QSize& size) {
            return QString("crop=%1:%2:%3:%4,scale=%5:%6:flags=lanczos,setsar=1").arg(m_edit.crop.width()).arg(m_edit.crop.height()).arg(m_edit.crop.x()).arg(m_edit.crop.y()).arg(size.width()).arg(size.height());
        };
        if (kind == Kind::Gif) {
            // Small and slow enough to be sent: 480 wide at most, 15 images a second, in the 256 colors that suit it best.
            const QSize whole = m_edit.crop.size(); const int width = std::max(2, std::min(480, whole.width()) & ~1);
            const QSize size(width, std::max(2, qRound(double(whole.height()) * width / whole.width()) & ~1));
            graph.append(pictureSource + QStringLiteral("fps=15,") + framed(size) + QStringLiteral(",split[g0][g1];[g0]palettegen=stats_mode=diff[gp];[g1][gp]paletteuse=dither=bayer:bayer_scale=4:diff_mode=rectangle[v]"));
        } else graph.append(pictureSource + framed(m_outputSize) + QStringLiteral("[v]"));
    }
    QStringList filtered, filteredNames;
    for (int track = 0; track < filteredTracks.size(); ++track) {
        const QString name = QString("a%1").arg(track);
        const QString read = cleanedInputs.contains(track) ? QString("%1:0").arg(cleanedInputs[track]) : QString("0:%1").arg(filteredTracks[track].stream);
        const QString source = joined ? QString("[j%1]").arg(track) : QString("[%1]aresample=48000:async=1:first_pts=0,aformat=channel_layouts=stereo,").arg(read);
        graph.append(source + QString("volume=%1,apad=whole_dur=%2[%3]").arg(filteredTracks[track].volume, 0, 'f', 6).arg(preciseSeconds(durationUs), name));
        filtered.append(name); filteredNames.append(filteredTracks[track].name);
    }
    if (!m_edit.separateTracks && !filtered.isEmpty()) {
        QString sources; for (const auto& name : filtered) sources += '[' + name + ']';
        graph.append(sources + QString("amix=inputs=%1:normalize=0:duration=longest,aeval=exprs='clip(val(0),-1,1)|clip(val(1),-1,1)',aformat=channel_layouts=stereo[mix]").arg(filtered.size()));
        outputs.append({false, QStringLiteral("[mix]"), filtered.size() == 1 ? filteredNames.first() : trText("Mixage")});
    } else for (int at = 0; at < filtered.size(); ++at) outputs.append({false, '[' + filtered[at] + ']', filteredNames[at]});
    int copied = 0; for (const auto& output : outputs) copied += output.copy;
    if (!graph.isEmpty()) args << "-filter_complex" << graph.join(';');
    if (kind != Kind::Sound) args << "-map" << (m_copyVideo ? QString("0:%1").arg(m_info.videoStream) : "[v]");
    for (const auto& output : outputs) args << "-map" << output.source;
    // Everything copied from its start to its end needs no length.
    const bool whole = !joined && m_startUs <= 0 && m_endUs >= m_info.durationMs * 1000;
    if (!(m_copyVideo && copied && copied == outputs.size() && whole)) args << "-t" << preciseSeconds(durationUs);
    if (kind == Kind::Gif) { args << "-an" << "-loop" << "0" << "-progress" << "pipe:1" << "-nostats" << "-f" << "gif" << m_output; return args; }
    if (kind != Kind::Sound) args << "-c:v" << (m_copyVideo ? "copy" : encoder);
    if (!m_copyVideo && kind != Kind::Sound) {
        const bool best = m_options.maxBytes || m_options.highQuality || m_options.keepQuality;
        args << "-pix_fmt" << (encoder == "libsvtav1" ? "yuv420p10le" : encoder.endsWith("_qsv") ? "nv12" : "yuv420p") << "-b:v" << QString::number(m_videoBitrate);
        if (encoder.endsWith("nvenc")) {
            args << "-preset" << (best ? "p7" : "p4");
            if (best) args << "-tune" << "hq" << "-rc" << "vbr" << "-multipass" << "fullres" << "-rc-lookahead" << "32" << "-spatial-aq" << "1" << "-temporal-aq" << "1" << "-bf" << "3";
            // A constant quality is given its ceiling: left without one, NVENC holds HEVC to some 20 Mbit/s whatever
            // the quality asked, and lets H.264 spend far more than the original it copies (measured: 104 Mbit/s for
            // a clip at 64). The ceiling is what the original spends at its busiest; nine tenths of it when lightening,
            // at a quality where nothing shows (24: VMAF 96 on a fast game, 97 on a calm one, against 97.5 at 16).
            // An average to aim at is of no use here: NVENC ignores it beside a constant quality, and without that
            // quality it stops well short of it (7.5 Mbit/s for a calm passage recorded at 24).
            if (m_options.highQuality || m_options.keepQuality) {
                const qint64 most = m_lighten ? m_ceiling * 9 / 10 : m_ceiling;
                args << "-b:v" << "0" << "-cq" << (m_lighten ? "24" : "16") << "-maxrate:v" << QString::number(most) << "-bufsize:v" << QString::number(std::min<qint64>(2000000000, most * 2));
            }
        } else if (m_options.keepQuality && encoder.endsWith("_amf")) args << "-usage" << "transcoding" << "-quality" << "quality" << "-rc" << "cqp" << "-qp_i" << (m_lighten ? "22" : "16") << "-qp_p" << (m_lighten ? "24" : "18");
        else if (m_options.keepQuality && encoder.endsWith("_qsv")) args << "-preset" << "slow" << "-global_quality" << (m_lighten ? "24" : "18") << "-b:v" << "0";
        // Only the chip of the card, never a software encoder of Windows; its quality goes from 0 to 100.
        else if (m_options.keepQuality && encoder.endsWith("_mf")) args << "-hw_encoding" << "1" << "-rate_control" << "quality" << "-quality" << (m_lighten ? "65" : "80");
        // A picture a copy can start on every two seconds, as the replay writes them: this clip can be cut again without loss.
        if (m_options.keepQuality) args << "-g" << QString::number(std::max(1, qRound(m_info.fps * 2)));
        if (encoder == "libsvtav1") args << "-preset" << "6" << "-svtav1-params" << "lp=2:tune=0";
        if (encoder == "libkvazaar") args << "-kvazaar-params" << "threads=2";
        if (m_pass) args << "-pass" << QString::number(m_pass) << "-passlogfile" << QDir(m_passDirectory->path()).filePath("video");
        if (m_options.maxBytes && encoder != "libsvtav1") args << "-maxrate:v" << QString::number(m_videoBitrate * 2) << "-bufsize:v" << QString::number(std::min<qint64>(2000000000, m_videoBitrate * 4));
        if (encoder.startsWith("hevc")) args << "-tag:v" << "hvc1";
    }
    using AudioFormat = ClipExportOptions::AudioFormat;
    const bool mp3 = kind == Kind::Sound && m_options.audioFormat == AudioFormat::Mp3;
    const bool wav = kind == Kind::Sound && m_options.audioFormat == AudioFormat::Wav;
    if (kind == Kind::Sound) args << "-vn";
    if (!outputs.isEmpty()) {
        if (mp3) args << "-c:a" << "libmp3lame" << "-b:a" << "320k" << "-ar" << "48000";
        else if (wav) args << "-c:a" << "pcm_s16le" << "-ar" << "48000";
        else if (copied == outputs.size()) args << "-c:a" << "copy";
        else if (!copied) args << "-c:a" << "aac" << "-b:a" << QString::number(m_audioBitrate) << "-ar" << "48000";
        else for (int at = 0; at < outputs.size(); ++at) {
            if (outputs[at].copy) args << QString("-c:a:%1").arg(at) << "copy";
            else args << QString("-c:a:%1").arg(at) << "aac" << QString("-b:a:%1").arg(at) << QString::number(m_audioBitrate) << QString("-ar:a:%1").arg(at) << "48000";
        }
        for (int at = 0; at < outputs.size(); ++at) args << QString("-metadata:s:a:%1").arg(at) << "handler_name=" + outputs[at].name;
    } else args << "-an";
    // Global metadata, stream metadata and chapter copying are independent in FFmpeg.
    args << "-map_metadata" << "-1";
    if (m_options.publicCopy) args << "-map_metadata:s" << "-1" << "-map_chapters" << "-1";
    else args << "-metadata" << QStringLiteral("comment=") + fileComment();
    args << "-progress" << "pipe:1" << "-nostats";
    if (m_pass == 1) args << "-f" << "null" << "-";
    else if (mp3) args << "-f" << "mp3" << m_output;
    else if (wav) args << "-f" << "wav" << "-rf64" << "auto" << m_output;
    else if (kind == Kind::Sound) args << "-movflags" << "+faststart" << "-f" << "ipod" << m_output;
    else args << "-movflags" << "+faststart" << "-f" << "mp4" << m_output;
    return args;
}
// The parts of a copy, each in its file, written end to end into the export: nothing is encoded.
// They come from one file and share what describes their video: their packets are written as they are, untouched.
QStringList ClipExporter::joinArguments() const {
    QStringList args{"-nostdin", "-hide_banner", "-loglevel", "error", "-y", "-protocol_whitelist", "file,pipe", "-f", "concat", "-safe", "0", "-auto_convert", "0", "-i", QDir(m_partDirectory->path()).filePath("parts.txt"), "-map", "0", "-c", "copy"};
    if (m_info.videoCodec == QLatin1String("hevc")) args << "-tag:v" << "hvc1";
    const auto names = trackNames(); for (int at = 0; at < names.size(); ++at) args << QString("-metadata:s:a:%1").arg(at) << "handler_name=" + names[at];
    args << "-map_metadata" << "-1";
    if (m_options.publicCopy) args << "-map_metadata:s" << "-1" << "-map_chapters" << "-1";
    else args << "-metadata" << QStringLiteral("comment=") + fileComment();
    args << "-progress" << "pipe:1" << "-nostats" << "-movflags" << "+faststart" << "-f" << "mp4" << m_temporary->fileName();
    return args;
}
void ClipExporter::launch() {
    using Kind = ClipExportOptions::Kind;
    if (m_options.kind == Kind::Video && m_encoder.isEmpty()) m_encoder = m_encoders.takeFirst();
    if (m_options.maxBytes && !m_copyVideo && m_options.autoResize) m_outputSize = sizedOutput(m_edit.crop.size(), m_videoBitrate, m_info.fps, m_options.codec);
    if (m_options.maxBytes && m_encoder == "libsvtav1" && !m_copyVideo && !m_pass) m_pass = 1;
    // A copy of several parts writes each to a file of its own, in a folder beside the export, then joins them.
    bool pieces = m_copyVideo && m_parts.size() > 1, ready = true;
    if (pieces && !m_partDirectory) m_partDirectory = std::make_unique<QTemporaryDir>(QFileInfo(m_destination).absoluteDir().filePath(".clipsapp-parts-XXXXXX"));
    if (pieces) ready = m_partDirectory->isValid();
    if (pieces && ready && m_joining) {
        // Named without their folder, beside the list: no character of a path has to be escaped.
        QByteArray list("ffconcat version 1.0\n"); for (int part = 0; part < m_parts.size(); ++part) list += "file '" + QByteArray::number(part) + ".mp4'\n";
        QFile file(QDir(m_partDirectory->path()).filePath("parts.txt")); ready = file.open(QIODevice::WriteOnly) && file.write(list) == list.size();
    }
    // The parts cannot be kept apart: the video is encoded instead, all of them at once.
    if (pieces && !ready) { m_copyVideo = false; m_copiedTracks.clear(); m_parts = chosenParts(m_edit); m_part = 0; m_joining = false; m_doneUs = 0; m_partDirectory.reset(); pieces = false; }
    m_startUs = pieces ? m_parts[m_part].startUs : m_parts.first().startUs; m_endUs = pieces ? m_parts[m_part].endUs : m_parts.last().endUs;
    m_output = pieces && !m_joining ? QDir(m_partDirectory->path()).filePath(QString("%1.mp4").arg(m_part)) : m_temporary->fileName();
    const QString stage = m_options.kind == Kind::Gif ? trText("Création du GIF") : m_options.kind == Kind::Sound ? trText("Export du son")
        : m_options.keepQuality && !m_options.maxBytes ? (m_lighten ? trText("Export allégé : la vidéo est réencodée sans perte visible") : m_gaveUp ? trText("Ce clip est déjà à son poids utile : export sans perte") : m_copyVideo ? trText("Export sans perte : la vidéo est copiée telle quelle") : trText("Export en qualité maximale")) : m_options.highQuality ? trText("Export de la version haute qualité") : m_copyVideo ? trText("Préparation du partage sans réencoder la vidéo") : m_pass == 1 ? trText("Analyse du clip pour la compression") : m_sizeAttempts ? trText("Ajustement pour respecter le plafond") : trText("Compression du clip");
    // Said once: the parts of a copy follow each other under the same words.
    if (!(pieces && (m_part > 0 || m_joining))) emit stageChanged(stage);
    m_progress.clear(); m_log.clear(); m_written = 0; m_process.start(m_executable, pieces && m_joining ? joinArguments() : arguments(m_encoder));
    // The parts of a copy after the first go on from where the progress is.
    if (!(pieces && (m_part > 0 || m_joining))) emit progress(m_pass == 2 ? 50 : 0);
}
void ClipExporter::exportPlain() {
    m_gaveUp = true; m_lighten = false; m_copyVideo = m_plainCopy; m_parts = m_plainParts; m_part = 0; m_joining = false; m_doneUs = 0; m_copiedTracks = m_plainTracks;
    m_encoders = m_allEncoders; m_encoder.clear(); m_pass = 0; m_videoBitrate = std::max<qint64>(20000000, m_info.videoBitrate); launch();
}
void ClipExporter::cancel() { if (m_running) { m_cancelled = true; m_process.kill(); } }
void ClipExporter::finish(int code, QProcess::ExitStatus status) {
    if (!m_running) return;
    m_log = (m_log + m_process.readAllStandardError()).right(32768);
    // A lightening stopped because it gained too little, or that ends too close to the plain copy, gives way to that copy.
    if (!m_cancelled && m_lighten && m_plainCopy && (m_gaveUp || (code == 0 && status == QProcess::NormalExit && QFileInfo(m_temporary->fileName()).size() > 0.85 * m_plainBytes))) { exportPlain(); return; }
    // A copy that fails is encoded instead, from the chosen frames; then a track copied as it is, encoded
    // too; then the next encoder.
    const bool failure = !m_cancelled && (code != 0 || status != QProcess::NormalExit);
    if (failure && (m_copyVideo || (m_options.keepQuality && !m_copiedTracks.isEmpty()) || !m_encoders.isEmpty())) {
        if (m_copyVideo) { m_copyVideo = false; m_copiedTracks.clear(); m_parts = chosenParts(m_edit); m_part = 0; m_joining = false; m_doneUs = 0; m_partDirectory.reset(); }
        else if (m_options.keepQuality && !m_copiedTracks.isEmpty()) m_copiedTracks.clear();
        else m_encoder.clear();
        m_pass = 0; launch(); return;
    }
    // A part of a copy is written: the next one follows, then they are joined.
    if (!m_cancelled && !failure && m_copyVideo && m_parts.size() > 1 && !m_joining) {
        m_doneUs += m_endUs - m_startUs; if (++m_part >= m_parts.size()) m_joining = true;
        launch(); return;
    }
    if (!m_cancelled && code == 0 && status == QProcess::NormalExit && m_pass == 1) { m_pass = 2; launch(); return; }
    if (!m_cancelled && code == 0 && status == QProcess::NormalExit && m_options.maxBytes && QFileInfo(m_temporary->fileName()).size() > m_options.maxBytes) {
        const auto actual = QFileInfo(m_temporary->fileName()).size();
        if (m_copyVideo) { m_copyVideo = false; m_copiedTracks.clear(); }
        else m_videoBitrate = qint64(m_videoBitrate * std::min(0.94, m_options.maxBytes / double(actual) * 0.97));
        if (++m_sizeAttempts <= 4 && m_videoBitrate >= 48000) { m_pass = 0; launch(); return; }
        m_running = false; release(); emit failed(trText("Le plafond n'a pas pu être respecté. Augmentez la taille ou réduisez la durée.")); return;
    }
    m_running = false;
    if (m_cancelled) { release(); emit cancelled(); return; }
    if (code != 0 || status != QProcess::NormalExit) {
        release(); emit failed(trText("L'export a échoué.\n") + QString::fromUtf8(m_log).right(4000)); return;
    }
    if (!m_temporary->rename(m_destination)) { const auto error = m_temporary->errorString(); release(); emit failed(trText("Impossible de finaliser le fichier exporté : ") + error); return; }
    m_outcome = m_lighten ? Outcome::Lightened : m_gaveUp ? Outcome::AlreadyLight : m_copyVideo ? Outcome::Copied : Outcome::Encoded;
    m_temporary->setAutoRemove(false); release(); emit progress(100); emit completed(m_destination);
}
}
