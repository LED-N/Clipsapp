#pragma once
#include "clip_edit.h"
#include <QObject>
#include <QProcess>
#include <QTemporaryFile>
#include <QTemporaryDir>
#include <memory>
namespace clipsapp {
struct ClipExportOptions {
    bool highQuality = false;
    qint64 maxBytes = 0;
    QString codec = "h264";
    bool autoResize = true;
    bool tryCopyVideo = true;
    // The export of the editor, without a size limit: nothing is lost that can be kept (planEditorExport).
    // "exactStart" starts on the chosen frame, the video encoded again, rather than on the picture before it.
    bool keepQuality = false, exactStart = false;
    // With keepQuality, a lighter file: the video is encoded again, from the chosen frame, at a quality where
    // nothing shows, and never spends more than nine tenths of the original. A clip that gains too little
    // from it is exported as keepQuality alone would, without loss, whenever a copy can be made.
    bool lighten = false;
    // What is written: the clip, or its picture alone as an animated GIF (480 wide at most, 15 images
    // a second), or its mixed sound alone. Neither creates a library clip.
    enum class Kind { Video, Gif, Sound };
    Kind kind = Kind::Video;
    // Outbound copies omit source tags, chapter times and local editing markers.
    bool publicCopy = false;
    enum class AudioFormat { M4a, Mp3, Wav };
    AudioFormat audioFormat = AudioFormat::M4a;
    QString suffix() const;
};
// A part of the clip an export writes, in µs from the start of the clip.
struct ExportPart { qint64 startUs = 0, endUs = 0; };
// Whether a clip in this video codec can be lightened: encoded again in the same codec.
bool canLighten(const ClipInfo& info);
// What an encoding of this edit may spend at most, in bit/s: what the original spends over its busiest
// seconds, for the part of the image that is kept.
qint64 videoCeiling(const ClipInfo& info, const ClipEdit& edit, qint64 sourceBytes);
// What the export of the editor does, decided the same way the exporter decides it. The video is copied
// as it is when only the length or the sound changes, and so is each track left as it sounds when the export
// starts on such a picture. A copy
// starts on a picture the video can start on (one every 2 s in a clip of the replay): unless exactStart
// asks for the chosen frame, the start moves back to the one at or before it. Cropped, or in a format a
// copy cannot keep, the video is encoded again at the highest quality.
struct EditorExportPlan {
    bool copyVideo = false;
    // The chosen start falls between two such pictures: a copy has to start before it.
    bool startMoves = false;
    // Where the export starts, in µs from the start of the clip.
    qint64 startUs = 0;
    // The audio streams copied as they are.
    QList<int> copiedTracks;
    // The parts written, end to end: the passages kept. Copied, each starts on a picture a copy can start
    // on, at or before the one chosen; two parts that would then overlap are written as one.
    QList<ExportPart> parts;
    // What a copy keeps beyond what was chosen, in µs, and how many removed passages it cannot remove at all.
    qint64 extraUs = 0; int cutsKept = 0;
};
// "lighten": the video is encoded again from the chosen frame, whatever a copy could do.
EditorExportPlan planEditorExport(const ClipInfo& info, const ClipEdit& edit, bool exactStart, bool lighten = false);
// The encoders an export that keeps the quality tries for a clip in this video codec: those of the same
// codec first, on the card of each maker, then H.264 and the processor's.
QStringList qualityEncoders(const QString& videoCodec);
// What a size-capped export will do, decided the same way the exporter decides it,
// so the interface can announce the result before any encoding starts.
struct SizedExportPlan {
    bool feasible = true, copyVideo = false;
    qint64 videoBitrate = 0, audioBitrate = 192000, estimatedBytes = 0;
    QSize outputSize;
};
SizedExportPlan planSizedExport(const ClipInfo& info, const ClipEdit& edit, qint64 sourceBytes, const ClipExportOptions& options);
class ClipExporter final : public QObject {
    Q_OBJECT
public:
    explicit ClipExporter(QObject* parent = nullptr, QString executable = {});
    ~ClipExporter() override;
    bool start(const ClipInfo& info, const ClipEdit& edit, const QString& destination, QString& error,
               QStringList encoders = {"h264_nvenc", "h264_amf", "libopenh264"}, ClipExportOptions options = {});
    void cancel();
    bool running() const { return m_running; }
    // What became of the video of the last export that completed.
    enum class Outcome { Copied, Encoded, Lightened, AlreadyLight };
    Outcome outcome() const { return m_outcome; }
    // What the video of that export would weigh copied as it is, in bytes: what a lightened one is compared with.
    qint64 plainVideoBytes() const { return m_plainBytes; }
signals:
    void progress(int percent);
    void completed(const QString& path);
    void failed(const QString& error);
    void cancelled();
    void stageChanged(const QString& text);
private:
    void launch();
    QStringList arguments(const QString& encoder) const;
    void finish(int code, QProcess::ExitStatus status);
    // Gives up lightening: the export goes on as it would have without it.
    void exportPlain();
    QStringList joinArguments() const;
    // What the audio streams written are called, in order.
    QStringList trackNames() const;
    QString fileComment() const;
    void release();
    qint64 length() const;
    QProcess m_process;
    QString m_executable, m_destination;
    ClipInfo m_info;
    ClipEdit m_edit;
    QStringList m_encoders;
    QByteArray m_progress, m_log;
    std::unique_ptr<QTemporaryFile> m_temporary;
    std::unique_ptr<QTemporaryDir> m_passDirectory, m_partDirectory;
    ClipExportOptions m_options;
    QString m_encoder;
    qint64 m_videoBitrate = 20000000, m_audioBitrate = 192000;
    QSize m_outputSize;
    int m_pass = 0, m_sizeAttempts = 0;
    bool m_copyVideo = false;
    // The parts written. An encoding reads them all at once; a copy of several writes each to a file of its
    // own ("m_part" is the one being written), then joins them ("m_joining").
    QList<ExportPart> m_parts; int m_part = 0; bool m_joining = false; qint64 m_doneUs = 0;
    // The part the process under way reads, where it writes, and the audio streams copied as they are.
    qint64 m_startUs = 0, m_endUs = 0; QString m_output;
    QList<int> m_copiedTracks;
    bool m_running = false, m_cancelled = false;
    // Lightening: what the export does without it, to fall back on; what the copy would weigh; how much of
    // the file is written; and whether the encoding was stopped because it gained too little.
    bool m_lighten = false, m_plainCopy = false, m_gaveUp = false;
    QList<ExportPart> m_plainParts; qint64 m_plainBytes = 0, m_written = 0;
    // What an encoding of the video may spend at most (videoCeiling).
    qint64 m_ceiling = 0;
    QList<int> m_plainTracks; QStringList m_allEncoders;
    Outcome m_outcome = Outcome::Encoded;
};
}
