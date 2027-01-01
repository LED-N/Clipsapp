// A manual probe of the noise reduction of the editor: cleans one track of a clip at a level, as Clipsapp does,
// says how long it took, and writes the cleaned sound where it is asked for. The clip is not changed.
#include "media/clip_reader.h"
#include "media/track_denoise.h"
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <atomic>
#include <cstdio>
#include <vector>
using namespace clipsapp;
int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);
    QCommandLineParser parser; parser.addHelpOption();
    parser.addOption({"input", "The clip", "path"}); parser.addOption({"track", "Which audio track, from 0", "rank", "0"});
    parser.addOption({"level", "normal or strong", "level", "normal"}); parser.addOption({"output", "Where the cleaned sound is written", "path"}); parser.process(application);
    QTemporaryDir folder; setDenoiseFolder(folder.path());
    ClipInfo info; try { info = ClipReader(parser.value("input"), false, true).info(); } catch (const std::exception& error) { std::fprintf(stderr, "%s\n", error.what()); return 2; }
    const int rank = parser.value("track").toInt(); if (rank < 0 || rank >= info.audio.size()) return 3;
    const auto mode = parser.value("level") == QLatin1String("strong") ? TrackDenoise::Strong : TrackDenoise::Normal; const int stream = info.audio[rank].stream;
    TrackDenoiser denoiser; QElapsedTimer clock; clock.start(); int code = 1;
    QObject::connect(&denoiser, &TrackDenoiser::finished, &application, [&] {
        std::printf("%s : %.1f s de son nettoyés en %.2f s\n", qUtf8Printable(info.audio[rank].name), info.durationMs / 1000.0, clock.elapsed() / 1000.0);
        // Where the cleaned sound stands against the track as the player reads it, at several moments of the clip.
        DenoisedSound sound; sound.open(denoisedTrackPath(info.path, stream, mode)); ClipReader reader(info.path, false, true); auto edit = defaultEdit(info); TrackEdit raw; for (const auto& track : edit.tracks) if (track.stream == stream) raw = track; std::atomic_bool stop{false};
        for (qint64 at = 3000; at + 2000 < info.durationMs; at += 8000) {
            constexpr int count = 9600, reach = 960; std::vector<float> heard(size_t(count) * 2), cleaned(size_t(count + 2 * reach) * 2);
            reader.seek(at); reader.readUntil(at + 400, stop); reader.mix(at * 48, count, {raw}, heard.data()); sound.addTo(at * 48 - reach, count + 2 * reach, 1, cleaned.data());
            double best = -1; int where = 0;
            for (int lag = 0; lag <= 2 * reach; ++lag) { double score = 0; for (int frame = 1; frame < count; ++frame) score += double(heard[size_t(frame) * 2] - heard[size_t(frame - 1) * 2]) * (cleaned[size_t(frame + lag) * 2] - cleaned[size_t(frame + lag - 1) * 2]); if (score > best) { best = score; where = lag - reach; } }
            std::printf("  %5.1f s : décalage %d échantillons\n", at / 1000.0, where);
        }
        QFile::remove(parser.value("output")); code = !parser.isSet("output") || QFile::copy(denoisedTrackPath(info.path, stream, mode), parser.value("output")) ? 0 : 4; application.quit();
    });
    QObject::connect(&denoiser, &TrackDenoiser::failed, &application, [&](const QString&, int, TrackDenoise, const QString& error) { std::fprintf(stderr, "%s\n", qUtf8Printable(error)); application.quit(); });
    denoiser.request(info, stream, mode); application.exec(); return code;
}
