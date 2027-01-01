// A manual probe: the export of the editor on a local clip, read without being modified, with the
// encoders of this machine. It writes the exported file in the folder given and says what became of
// the video, how long it took and what it weighs.
#include "media/clip_exporter.h"
#include "media/clip_reader.h"
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdio>
using namespace clipsapp;
int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);
    QCommandLineParser parser; parser.addHelpOption();
    parser.addOption({"input", "Clip to export, only read", "file"});
    parser.addOption({"output-dir", "Folder of the exported file", "directory"});
    parser.addOption({"name", "Name of the exported file", "name", "export.mp4"});
    parser.addOption({"start", "Start of the cut, in seconds", "seconds", "0"});
    parser.addOption({"end", "End of the cut, in seconds; the end of the clip when absent", "seconds"});
    parser.addOption({"exact", "Start on the chosen frame rather than on the picture before it"});
    parser.addOption({"lighten", "Lighten the video"});
    parser.addOption({"cut", "Remove this passage, in seconds: from:to. May be given several times, in order", "passage"});
    parser.addOption({"gif", "Write an animated GIF"}); parser.addOption({"sound", "Write the sound alone, as M4A"}); parser.addOption({"mixed", "One mixed track rather than each on its own"});
    parser.addOption({"crop", "Keep this part of the image: width:height:x:y", "crop"}); parser.process(application);
    if (!parser.isSet("input") || !parser.isSet("output-dir")) return 2;
    QDir directory(parser.value("output-dir")); if (!QDir().mkpath(directory.path())) return 2;
    QJsonObject report; int code = 1;
    try {
        ClipInfo info; { ClipReader reader(parser.value("input"), false, true); info = reader.info(); }
        auto edit = defaultEdit(info); edit.separateTracks = true; edit.startMs = qRound64(parser.value("start").toDouble() * 1000);
        if (parser.isSet("end")) edit.endMs = std::min<qint64>(info.durationMs, qRound64(parser.value("end").toDouble() * 1000));
        if (const auto parts = parser.value("crop").split(':'); parts.size() == 4) edit.crop = boundedCrop({parts[2].toInt(), parts[3].toInt(), parts[0].toInt(), parts[1].toInt()}, info.size);
        for (const auto& cut : parser.values("cut")) if (const auto ends = cut.split(':'); ends.size() == 2) edit.cuts.append({qRound64(ends[0].toDouble() * 1000), qRound64(ends[1].toDouble() * 1000)});
        if (parser.isSet("mixed")) edit.separateTracks = false;
        if (const auto problem = validateEdit(info, edit); !problem.isEmpty()) throw std::runtime_error(problem.toStdString());
        ClipExportOptions options; options.keepQuality = true; options.exactStart = parser.isSet("exact"); options.lighten = parser.isSet("lighten");
        options.kind = parser.isSet("gif") ? ClipExportOptions::Kind::Gif : parser.isSet("sound") ? ClipExportOptions::Kind::Sound : ClipExportOptions::Kind::Video;
        const auto plan = planEditorExport(info, edit, options.exactStart, options.lighten && canLighten(info));
        QJsonArray parts; for (const auto& part : plan.parts) parts.append(QJsonArray{part.startUs / 1e6, part.endUs / 1e6});
        report.insert("plan", QJsonObject{{"copyVideo", plan.copyVideo}, {"startMoves", plan.startMoves}, {"extraSeconds", plan.extraUs / 1e6}, {"cutsKept", plan.cutsKept}, {"parts", parts}});
        const qint64 sourceBytes = QFileInfo(info.path).size();
        for (const auto& [key, value] : QJsonObject{{"codec", info.videoCodec}, {"averageMbps", info.videoBitrate / 1e6}, {"busiestMbps", info.videoPeakBitrate / 1e6}, {"ceilingMbps", videoCeiling(info, edit, sourceBytes) / 1e6}, {"seconds", keptDuration(edit) / 1000.0}}.toVariantMap().asKeyValueRange()) report.insert(key, QJsonValue::fromVariant(value));
        const auto path = directory.filePath(parser.value("name")); QFile::remove(path);
        ClipExporter exporter; QString error, failure, stages; bool done = false;
        QObject::connect(&exporter, &ClipExporter::stageChanged, [&](const QString& text) { stages += (stages.isEmpty() ? QString() : QStringLiteral(" → ")) + text; });
        QObject::connect(&exporter, &ClipExporter::completed, [&](const QString&) { done = true; application.quit(); });
        QObject::connect(&exporter, &ClipExporter::failed, [&](const QString& text) { failure = text; application.quit(); });
        QElapsedTimer clock; clock.start();
        if (!exporter.start(info, edit, path, error, qualityEncoders(info.videoCodec), options)) throw std::runtime_error(error.toStdString());
        application.exec();
        if (!done) throw std::runtime_error(failure.toStdString());
        const qint64 bytes = QFileInfo(path).size(); const char* outcomes[]{"copied", "encoded", "lightened", "alreadyLight"};
        report.insert("outcome", outcomes[int(exporter.outcome())]); report.insert("stages", stages); report.insert("tookSeconds", clock.elapsed() / 1000.0);
        report.insert("megabytes", bytes / 1e6); report.insert("mbps", bytes * 8 / 1e6 / std::max(0.05, keptDuration(edit) / 1000.0));
        if (exporter.plainVideoBytes() > 0) report.insert("plainMegabytes", exporter.plainVideoBytes() / 1e6);
        code = 0;
    } catch (const std::exception& error) { report.insert("error", QString::fromUtf8(error.what())); }
    const auto json = QJsonDocument(report).toJson(QJsonDocument::Indented); std::fwrite(json.constData(), 1, size_t(json.size()), stdout);
    return code;
}
