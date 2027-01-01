#include "core/variant.h"
#include <QScopeGuard>
#include <QtTest>
#include <QAction>
#include <QCheckBox>
#include <QMenu>
#include <QSystemTrayIcon>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QSlider>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QComboBox>
#include <QSplitter>
#include <QListWidget>
#include <QPushButton>
#include <QAbstractButton>
#include <QAbstractScrollArea>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QUrl>
#include <QTemporaryDir>
#include <QScrollArea>
#include <QScrollBar>
#include <QProcess>
#include <QtConcurrent/QtConcurrentRun>
#include "capture/replay_engine.h"
#include "media/clip_reader.h"
#include "media/clip_player.h"
#include "media/clip_exporter.h"
#include "media/track_denoise.h"
#include "ui/widgets.h"
#include "ui/clip_editor.h"
#include "ui/video_canvas.h"
#include "ui/clip_timeline.h"
#include "ui/source_dialog.h"
#include "ui/main_window.h"
#include "capture/replay_engine.h"
#include "ui/theme.h"
#include "core/config_store.h"
#include "media/clip_analysis.h"
#include "ui/theme.h"
#include "ui/thumbnail_cache.h"
#include "ui/clip_list.h"
#include "platform/system_info.h"
#include "ui/library_page.h"
#include "ui/review_pane.h"
#include "ui/region_capture.h"
#include "platform/gamepad.h"
#include <QScreen>
#include "ui/discord_batch.h"
#include "ui/compressor_dialog.h"
#include "ui/compressor_page.h"
#include "ui/compress_batch.h"
#include "media/clip_compressor.h"
#include "ui/widgets.h"
#include "ui/replay_strip.h"
#include "ui/clip_viewer.h"
#include "ui/layout_keys.h"
#include "ui/update_service.h"
#include "ui/settings_page.h"
#include "ui/clip_feedback.h"
#include "ui/video_surface.h"
#include "ui/screenshot_editor.h"
#include "ui/image_viewer.h"
#include "ui/whats_new.h"
#include <QPainter>
#include "ui/image_markup.h"
#include "platform/windows_video.h"
#include <QKeySequenceEdit>
#include <QClipboard>
#include <QThreadPool>
#include <QColorDialog>
#include <QStackedWidget>
#include <QtEndian>
#include <QToolTip>
#include <QWindow>
#include <QVBoxLayout>
#include <windows.h>
#include "core/update.h"
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QShortcut>
#include <QWheelEvent>
#include "core/clip_library.h"
#include <cmath>
#include <memory>
namespace clipsapp { std::shared_ptr<CaptureBackend> createSyntheticCaptureBackend(const RecordingProfile&); }
using namespace clipsapp;
namespace {
double amplitude(const std::vector<float>& samples, double frequency) {
    double sine = 0, cosine = 0; const int frames = int(samples.size() / 2);
    for (int frame = 0; frame < frames; ++frame) {
        const double angle = 2 * 3.141592653589793 * frequency * frame / 48000;
        sine += samples[size_t(frame) * 2] * std::sin(angle); cosine += samples[size_t(frame) * 2] * std::cos(angle);
    }
    return 2 * std::sqrt(sine * sine + cosine * cosine) / frames;
}
QStringList clipPaths(const ClipListView* view) {
    QStringList paths;
    for (int row = 0; row < view->clips()->rowCount(); ++row) { const auto path = view->clips()->index(row, 0).data(ClipRole::Path).toString(); if (!path.isEmpty()) paths.append(path); }
    return paths;
}
// Screenshots of the interface under test, next to the test binary.
QString previewPath(const QString& name) { const QDir directory(QDir(QCoreApplication::applicationDirPath()).filePath("ui-previews")); directory.mkpath("."); return directory.filePath(name); }
QByteArray digest(const QString& path) { QFile file(path); if (!file.open(QIODevice::ReadOnly)) return {}; QCryptographicHash hash(QCryptographicHash::Sha256); hash.addData(&file); return hash.result(); }
}
class EditorTests final : public QObject {
    Q_OBJECT
private:
    // Keep copy/paste checks in Qt's process-local clipboard. The windows
    // platform plugin would read and overwrite the user's clipboard, even
    // when the widget under test is hidden.
    static void runWithPrivateClipboard() {
        QTemporaryDir output;
        QVERIFY(output.isValid());
        const auto result=output.filePath("result.txt");
        QProcess child;
        auto env=QProcessEnvironment::systemEnvironment();
        env.insert("QT_QPA_PLATFORM","offscreen");
#ifdef Q_OS_WIN
        env.insert("QT_QPA_FONTDIR",QDir::fromNativeSeparators(env.value("WINDIR"))+"/Fonts");
#endif
        child.setProcessEnvironment(env);
        child.start(QCoreApplication::applicationFilePath(),
                    {QString::fromLatin1(QTest::currentTestFunction()),"-o",result+",txt"});
        QVERIFY2(child.waitForFinished(45000),qPrintable(child.errorString()));
        QFile log(result);
        QVERIFY2(log.open(QIODevice::ReadOnly),child.readAllStandardError().constData());
        const auto report=log.readAll();
        QVERIFY2(child.exitStatus()==QProcess::NormalExit && !child.exitCode() && !report.contains("SKIP ")
                 && report.contains(QByteArray("PASS   : EditorTests::")+QTest::currentTestFunction()+"()"),report.constData());
    }
    QTemporaryDir m_directory;
    QString m_source;
    ClipInfo m_info;
    QByteArray m_digest;
    std::atomic_bool m_stop{false};
    QString exported(ClipEdit edit, const QString& name, ClipExportOptions options = {}, QStringList encoders = {"libopenh264"}) {
        ClipExporter exporter; QSignalSpy done(&exporter, &ClipExporter::completed), failed(&exporter, &ClipExporter::failed);
        QString error; const auto path = m_directory.filePath(name);
        if (!exporter.start(m_info, edit, path, error, encoders, options)) { QTest::qFail(qPrintable(error), __FILE__, __LINE__); return {}; }
        QElapsedTimer timeout; timeout.start();
        while (done.isEmpty() && failed.isEmpty() && timeout.elapsed() < 15000) QTest::qWait(20);
        if (done.isEmpty()) { QTest::qFail(qPrintable(failed.isEmpty() ? QString("Export timed out") : failed.first().first().toString()), __FILE__, __LINE__); return {}; }
        return path;
    }
    // The checksum of each packet of one stream ("v:0", "a:1"), read as it is stored; and the time of the first one.
    static QStringList packetSums(const QString& file, const QString& stream, qint64* firstPts = nullptr) {
        QProcess process; process.start(QDir(QCoreApplication::applicationDirPath()).filePath("ffmpeg.exe"), {"-nostdin", "-v", "error", "-i", file, "-map", "0:" + stream, "-c", "copy", "-f", "framemd5", "pipe:1"});
        if (!process.waitForFinished(10000) || process.exitCode()) return {};
        QStringList sums;
        for (const auto& line : QString::fromUtf8(process.readAllStandardOutput()).split('\n')) {
            const auto fields = line.split(','); if (line.startsWith('#') || fields.size() < 6) continue;
            if (firstPts && sums.isEmpty()) *firstPts = fields[2].trimmed().toLongLong();
            // The sixth field: what follows describes side data, such as the samples to skip at the start.
            sums.append(fields[5].trimmed());
        }
        return sums;
    }
    std::vector<float> samples(ClipReader& reader, const QList<TrackEdit>& tracks) {
        const int count = int(std::min<qint64>(48000, (reader.info().durationMs - 500) * 48));
        reader.seek(500); reader.readUntil(500 + count / 48 + 100, m_stop); std::vector<float> result(size_t(count) * 2);
        reader.mix(24000, count, tracks, result.data()); return result;
    }
private slots:
    void initTestCase() {
        applyTheme(*qobject_cast<QApplication*>(QCoreApplication::instance())); QVERIFY(m_directory.isValid());
        auto profile = AppConfig::defaults().profiles.first(); profile.video.width = 320; profile.video.height = 192; profile.video.fps = 30; profile.video.bitrateMbps = 5;
        for (auto& source : profile.sources) source.enabled = true;
        const auto backend = createSyntheticCaptureBackend(profile); std::atomic_bool stop{false};
        auto future = QtConcurrent::run([&] { return backend->run(stop, [](QString) {}); });
        QElapsedTimer timeout; timeout.start();
        while (backend->stats().videoFrames < 90 && !future.isFinished() && timeout.elapsed() < 6000) QTest::qWait(20);
        m_source = m_directory.filePath(QStringLiteral("Original avec été.mp4")); const auto saved = backend->save(m_source);
        stop = true; future.waitForFinished(); QVERIFY2(saved.error.isEmpty(), qPrintable(saved.error)); QVERIFY2(future.result().isEmpty(), qPrintable(future.result()));
        ClipReader reader(m_source, false); m_info = reader.info(); m_digest = digest(m_source);
        QCOMPARE(m_info.size, QSize(320, 192)); QCOMPARE(m_info.audio.size(), 3);
    }
    void decodesSeeksAndMixesAllTracksWithLiveVolumeAndMute() {
        ClipReader reader(m_source, false); reader.readUntil(300, m_stop);
        const auto first = reader.frameAt(0); QVERIFY(!first.isNull()); QCOMPARE(first.size(), QSize(320, 192));
        auto edit = defaultEdit(m_info);
        auto mixed = samples(reader, edit.tracks);
        for (double frequency : {330, 440, 550}) QVERIFY(qAbs(amplitude(mixed, frequency) - 0.12) < 0.015);
        edit.tracks[0].volume = 0.5; edit.tracks[1].volume = 1.25; edit.tracks[2].muted = true;
        mixed = samples(reader, edit.tracks);
        QVERIFY(qAbs(amplitude(mixed, 330) - 0.06) < 0.01); QVERIFY(qAbs(amplitude(mixed, 440) - 0.15) < 0.01); QVERIFY(amplitude(mixed, 550) < 0.005);
        reader.seek(1700); reader.readUntil(1850, m_stop); QVERIFY(!reader.frameAt(1700).isNull());
    }
    void soundStaysContinuousWhenAFileStampsItsAudioPacketsUnevenly() {
        // Some recorders date each audio packet at its arrival, five milliseconds early or late,
        // while the sound inside is continuous. Played at those dates it would crackle.
        const auto uneven = m_directory.filePath("uneven.mp4"); QProcess process;
        process.start(QDir(QCoreApplication::applicationDirPath()).filePath("ffmpeg.exe"), {"-nostdin", "-v", "error", "-i", m_source, "-map", "0", "-c", "copy", "-bsf:a", "setts=pts=PTS+240*sin(N*1.7):dts=DTS+240*sin(N*1.7)", uneven});
        QVERIFY(process.waitForFinished(15000)); QVERIFY2(process.exitCode() == 0, process.readAllStandardError().constData());
        ClipReader reader(uneven, false); auto edit = defaultEdit(reader.info()); QCOMPARE(edit.tracks.size(), 3);
        const auto mixed = samples(reader, {edit.tracks.first()}); QVERIFY(qAbs(amplitude(mixed, 330) - 0.12) < 0.015);
        // A 330 Hz tone of this level never moves by more than 0.006 between two samples: a hole or a doubled block does.
        float jump = 0; for (size_t sample = 2; sample < mixed.size(); sample += 2) jump = std::max(jump, std::abs(mixed[sample] - mixed[sample - 2]));
        QVERIFY2(jump < 0.03f, qPrintable(QString::number(jump)));
    }
    void playbackPausesSeeksEndsAtTrimBoundaryAndReleasesTheClip() {
        ClipPlayer player(nullptr, false); player.load(m_source);
        QTRY_VERIFY_WITH_TIMEOUT(player.snapshot().loaded || !player.snapshot().error.isEmpty(), 5000);
        QVERIFY2(player.snapshot().error.isEmpty(), qPrintable(player.snapshot().error)); QVERIFY(!player.snapshot().image.isNull());
        player.setPlaying(true); QTRY_VERIFY_WITH_TIMEOUT(player.snapshot().positionMs > 200, 3000);
        player.setPlaying(false); QTRY_VERIFY_WITH_TIMEOUT(!player.snapshot().playing && !player.snapshot().loading, 3000);
        const auto paused = player.snapshot().positionMs; QTest::qWait(100); QCOMPARE(player.snapshot().positionMs, paused);
        player.seek(1700); QTRY_VERIFY_WITH_TIMEOUT(!player.snapshot().loading && player.snapshot().positionMs == 1700, 3000);
        auto edit = defaultEdit(m_info); edit.startMs = 500; edit.endMs = 2000; player.setEdit(edit); player.setPlaying(true);
        QTRY_VERIFY_WITH_TIMEOUT(!player.snapshot().playing && player.snapshot().positionMs == 2000, 3000);
        player.close(); QVERIFY(!player.snapshot().loaded); QVERIFY(player.snapshot().image.isNull()); QVERIFY(player.snapshot().info.path.isEmpty());
    }
    void exportsTrimCropVolumesAndTwoNamedSeparateTracks() {
        auto edit = defaultEdit(m_info); edit.crop = {80, 48, 160, 96}; edit.startMs = 400; edit.endMs = 1800; edit.separateTracks = true;
        edit.tracks[0].volume = 0.5; edit.tracks[1].volume = 1.25; edit.tracks[2].muted = true;
        const auto path = exported(edit, QStringLiteral("Recadré pistes séparées.mp4")); QVERIFY(!path.isEmpty());
        ClipReader reader(path, false); const auto info = reader.info(); QCOMPARE(info.size, QSize(160, 96)); QCOMPARE(info.audio.size(), 2);
        QCOMPARE(info.audio[0].name, QString("Micro")); QCOMPARE(info.audio[1].name, QString("Jeu")); QVERIFY(qAbs(info.durationMs - 1400) <= 50);
        const auto mixed = samples(reader, defaultEdit(info).tracks);
        QVERIFY(qAbs(amplitude(mixed, 330) - 0.06) < 0.012); QVERIFY(qAbs(amplitude(mixed, 440) - 0.15) < 0.012); QVERIFY(amplitude(mixed, 550) < 0.005);
        QCOMPARE(digest(m_source), m_digest);
    }
    void exportsOneMixedTrackOrNoAudioAndPreservesTheSource() {
        auto edit = defaultEdit(m_info); edit.endMs = 1600; edit.tracks[2].muted = true;
        const auto path = exported(edit, "mix.mp4"); QVERIFY(!path.isEmpty());
        ClipReader reader(path, false); QCOMPARE(reader.info().audio.size(), 1); QCOMPARE(reader.info().audio.first().name, QString("Mixage"));
        const auto mixed = samples(reader, defaultEdit(reader.info()).tracks);
        QVERIFY(qAbs(amplitude(mixed, 330) - 0.12) < 0.015); QVERIFY(qAbs(amplitude(mixed, 440) - 0.12) < 0.015); QVERIFY(amplitude(mixed, 550) < 0.005);
        for (auto& track : edit.tracks) track.muted = true;
        const auto silentPath = exported(edit, "silent.mp4"); QVERIFY(!silentPath.isEmpty()); ClipReader silent(silentPath, false); QVERIFY(silent.info().audio.isEmpty());
        ClipExporter exporter; QString error; QVERIFY(!exporter.start(m_info, edit, m_source, error)); QCOMPARE(digest(m_source), m_digest);
    }
    void removedTracksAreExcludedFromDecodingAnalysisAndExport() {
        auto edit = defaultEdit(m_info); edit.tracks.removeAt(1); edit.tracks.removeLast();
        ClipReader reader(m_source, false); QVERIFY(reader.setAudioTracks(edit.tracks));
        const auto kept = samples(reader, defaultEdit(m_info).tracks);
        QVERIFY(amplitude(kept, 330) > 0.1); QVERIFY(amplitude(kept, 440) < 0.002); QVERIFY(amplitude(kept, 550) < 0.002);
        QVERIFY(reader.setAudioTracks(defaultEdit(m_info).tracks)); const auto restored = samples(reader, defaultEdit(m_info).tracks); QVERIFY(amplitude(restored, 440) > 0.1);
        const auto analysis = analyzeClip(m_source, m_stop, QList<int>{edit.tracks.first().stream});
        QVERIFY2(analysis.error.isEmpty(), qPrintable(analysis.error)); QCOMPARE(analysis.peaks.size(), 1); QCOMPARE(analysis.streams, QList<int>{edit.tracks.first().stream}); QVERIFY(!analysis.thumbnails.isEmpty());
        edit.endMs = 1600; const auto path = exported(edit, "removed-tracks.mp4"); QVERIFY(!path.isEmpty());
        ClipReader output(path, false); QCOMPARE(output.info().audio.size(), 1); QCOMPARE(output.info().audio.first().name, QString("Micro"));
        const auto sound = samples(output, defaultEdit(output.info()).tracks); QVERIFY(amplitude(sound, 330) > 0.1); QVERIFY(amplitude(sound, 440) < 0.002);
        QCOMPARE(digest(m_source), m_digest);
    }
    void editorStartsFromTheUsualLevelsAndAnExportIsNotMixedTwice() {
        const TrackMix mix{{mixKey("Micro"), 0.7}, {mixKey("discord"), 1.3}};
        ClipEditor editor; editor.setAttribute(Qt::WA_DontShowOnScreen); editor.resize(1050, 740); editor.show(); editor.setDefaultMix(mix); editor.openClip(m_source);
        auto* micro = editor.findChild<QSlider*>("track-volume-0"); QTRY_VERIFY_WITH_TIMEOUT((micro = editor.findChild<QSlider*>("track-volume-0")) && micro->isEnabled(), 5000);
        // Micro, Jeu, Discord: each track opens at its usual level, a track without one as it was recorded.
        QCOMPARE(micro->value(), 70); QCOMPARE(editor.findChild<QSlider*>("track-volume-1")->value(), 100); QCOMPARE(editor.findChild<QSlider*>("track-volume-2")->value(), 130);
        // The usual levels are not a change the user made to this clip: nothing to export yet.
        auto* exportButton = editor.findChild<QPushButton*>("export-clip"); auto* keep = editor.findChild<QPushButton*>("keep-mix"); auto* state = editor.findChild<QWidget*>("editor-state");
        QVERIFY(!exportButton->isEnabled()); QVERIFY(state->isHidden()); QVERIFY(keep->isHidden());
        QSignalSpy chosen(&editor, &ClipEditor::mixChosen);
        editor.findChild<QSlider*>("track-volume-1")->setValue(85); QVERIFY(!state->isHidden()); QVERIFY(!keep->isHidden()); QVERIFY(exportButton->isEnabled()); keep->click(); QCOMPARE(chosen.size(), 1);
        const auto kept = chosen.first().first().value<TrackMix>(); QCOMPARE(kept.value(mixKey("Jeu")), 0.85); QCOMPARE(kept.value(mixKey("Micro")), 0.7); QCOMPARE(kept.value(mixKey("Discord")), 1.3);
        editor.setDefaultMix(kept); QVERIFY(keep->isHidden()); QVERIFY(state->isHidden()); QVERIFY(!exportButton->isEnabled());
        editor.suspend();
        // What an export writes says its sound was mixed: read again, it keeps the levels it has.
        QVERIFY(!m_info.mixed); auto edit = defaultEdit(m_info, mix); QCOMPARE(edit.tracks[0].volume, 0.7); edit.separateTracks = true;
        const auto output = exported(edit, "usual-levels.mp4"); QVERIFY(!output.isEmpty());
        ClipReader reader(output, false); QVERIFY(reader.info().mixed); QCOMPARE(reader.info().audio.size(), 3); QCOMPARE(reader.info().audio.first().name, QString("Micro"));
        for (const auto& track : defaultEdit(reader.info(), mix).tracks) QCOMPARE(track.volume, 1.0);
    }
    void editorOnlyExportsChangesAndAdaptsToZeroOneOrManyAudioTracks() {
        ClipEditor editor; editor.setAttribute(Qt::WA_DontShowOnScreen); editor.resize(1050, 740); editor.show(); editor.openClip(m_source);
        auto* width = editor.findChild<QSpinBox*>("crop-width"); QTRY_VERIFY_WITH_TIMEOUT(width->isEnabled(), 5000);
        auto* exportButton = editor.findChild<QPushButton*>("export-clip"); auto* mode = editor.findChild<Segmented*>("export-audio-mode"); QVERIFY(exportButton); QVERIFY(mode);
        QVERIFY(!exportButton->isEnabled()); QVERIFY(!mode->isHidden());
        width->setValue(160); QVERIFY(exportButton->isEnabled()); width->setValue(320); QVERIFY(!exportButton->isEnabled());
        mode->setCurrentIndex(1); QVERIFY(exportButton->isEnabled()); mode->setCurrentIndex(0); QVERIFY(!exportButton->isEnabled());
        auto* volume = editor.findChild<QSlider*>("track-volume-0"); volume->setValue(50); QVERIFY(exportButton->isEnabled()); volume->setValue(100); QVERIFY(!exportButton->isEnabled());
        auto* timeline = editor.findChild<ClipTimeline*>();
        const auto remove = [&](int row) { auto* button = timeline->findChild<QAbstractButton*>(QString("track-remove-%1").arg(row)); QVERIFY(button); button->click(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); };
        remove(1); QCOMPARE(timeline->volumes().size(), 2); QVERIFY(!mode->isHidden()); QVERIFY(exportButton->isEnabled());
        remove(1); QCOMPARE(timeline->volumes().size(), 1); QVERIFY(mode->isHidden());
        remove(0); QCOMPARE(timeline->volumes().size(), 0); QVERIFY(mode->isHidden()); QCOMPARE(editor.findChild<QLabel*>("export-audio-summary")->text(), QStringLiteral("Export sans audio"));
        editor.findChild<QPushButton*>("restore-audio-tracks")->click(); QCOMPARE(timeline->volumes().size(), 3); QVERIFY(!mode->isHidden()); QVERIFY(!exportButton->isEnabled());
        editor.suspend();
    }
    void editorOffersTheOriginalForTrashOnlyAfterASuccessfulExportAndDisablesDuplicateExports() {
        ClipEditor editor; editor.setAttribute(Qt::WA_DontShowOnScreen); editor.show(); editor.openClip(m_source);
        auto* width = editor.findChild<QSpinBox*>("crop-width"); QTRY_VERIFY_WITH_TIMEOUT(width->isEnabled(), 5000);
        auto* exportButton = editor.findChild<QPushButton*>("export-clip"); auto* banner = editor.findChild<QWidget*>("export-banner"); QVERIFY(exportButton); QVERIFY(banner); QVERIFY(banner->isHidden());
        // The reason an export is unavailable is written next to the button.
        QVERIFY(editor.findChild<QLabel*>("export-note")->text().startsWith(QStringLiteral("Rien à exporter")));
        QString error; const auto unchanged = m_directory.filePath("ui-unchanged.mp4"); QVERIFY(!editor.exportTo(unchanged, error)); QVERIFY(!QFile::exists(unchanged));
        auto* exporter = editor.findChild<ClipExporter*>(); QSignalSpy done(exporter, &ClipExporter::completed), deleteRequested(&editor, &ClipEditor::deleteRequested), opened(&editor, &ClipEditor::openRequested);
        const auto path = m_directory.filePath("ui-edited.mp4");
        width->setValue(160); QVERIFY(static_cast<Tag*>(editor.findChild<QWidget*>("editor-state"))->text() == QStringLiteral("Modifié")); QVERIFY2(editor.exportTo(path, error), qPrintable(error));
        // The export is shown in the middle of the window, large, and Échap does not close it while it runs.
        auto* progress = editor.findChild<QDialog*>("export-dialog"); QVERIFY(progress); QVERIFY(progress->isVisible()); QVERIFY(!exportButton->isEnabled());
        QVERIFY(progress->findChild<QPushButton*>("cancel-export")->isVisible()); QVERIFY(progress->grab().save(previewPath("export-progress.png")));
        progress->reject(); QVERIFY(progress->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 10000); QVERIFY(QFile::exists(path)); QVERIFY(!banner->isHidden());
        // Then what was written, with what may follow; closing it leaves the same offer in the banner.
        QTRY_VERIFY_WITH_TIMEOUT(progress->findChild<QPushButton*>("export-open"), 3000); QVERIFY(progress->findChild<QPushButton*>("export-trash-original"));
        QTest::qWait(30); QVERIFY(progress->grab().save(previewPath("export-done.png"))); progress->findChild<QPushButton*>("export-close")->click(); QTRY_VERIFY_WITH_TIMEOUT(!editor.findChild<QDialog*>("export-dialog"), 3000);
        // Nothing is removed without an explicit click, and the click itself only asks.
        QVERIFY(deleteRequested.isEmpty()); QCOMPARE(digest(m_source), m_digest);
        QVERIFY(!exportButton->isEnabled()); QVERIFY(!editor.exportTo(m_directory.filePath("ui-duplicate.mp4"), error)); QCOMPARE(digest(m_source), m_digest);
        width->setValue(320); QVERIFY(!exportButton->isEnabled());
        width->setValue(158); QVERIFY(exportButton->isEnabled());
        QVERIFY2(editor.exportTo(m_directory.filePath("ui-edited-again.mp4"), error), qPrintable(error)); QVERIFY(banner->isHidden());
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 2, 10000); QVERIFY(!banner->isHidden());
        QDialog* again = nullptr; QTRY_VERIFY_WITH_TIMEOUT((again = editor.findChild<QDialog*>("export-dialog")) && again->findChild<QPushButton*>("export-open"), 3000);
        again->findChild<QPushButton*>("export-open")->click(); QCOMPARE(opened.size(), 1); QCOMPARE(opened.first().first().toString(), m_directory.filePath("ui-edited-again.mp4"));
        QTRY_VERIFY_WITH_TIMEOUT(!editor.findChild<QDialog*>("export-dialog"), 3000);
        editor.findChild<QPushButton*>("open-exported")->click(); QCOMPARE(opened.size(), 2);
        editor.findChild<QPushButton*>("trash-original")->click();
        QCOMPARE(deleteRequested.size(), 1); QCOMPARE(deleteRequested.first().first().toString(), m_source); QVERIFY(!deleteRequested.first()[1].toBool()); QCOMPARE(digest(m_source), m_digest); editor.suspend();
    }
    void editorTrimsAtThePlayheadAndStepsFrameByFrame() {
        ClipEditor editor; editor.setAttribute(Qt::WA_DontShowOnScreen); editor.resize(1220, 760); editor.show(); editor.openClip(m_source);
        auto* start = editor.findChild<QDoubleSpinBox*>("trim-start"); auto* end = editor.findChild<QDoubleSpinBox*>("trim-end"); QTRY_VERIFY_WITH_TIMEOUT(start->isEnabled(), 5000);
        auto* player = editor.findChild<ClipPlayer*>(); QCOMPARE(start->text(), QStringLiteral("00:00.000"));
        player->seek(1000); QTRY_VERIFY_WITH_TIMEOUT(!player->snapshot().loading && player->snapshot().positionMs == 1000, 3000);
        editor.findChild<QPushButton*>("trim-start-here")->click(); QCOMPARE(start->value(), 1.0); QCOMPARE(start->text(), QStringLiteral("00:01.000"));
        const auto frame = qRound64(1000.0 / m_info.fps);
        editor.findChild<QPushButton*>("frame-next")->click(); QTRY_VERIFY_WITH_TIMEOUT(!player->snapshot().loading && player->snapshot().positionMs == 1000 + frame, 3000);
        // A step never leaves the selection.
        editor.findChild<QPushButton*>("frame-previous")->click(); editor.findChild<QPushButton*>("frame-previous")->click(); QTRY_VERIFY_WITH_TIMEOUT(!player->snapshot().loading && player->snapshot().positionMs == 1000, 3000);
        // The same steps from the keyboard: the two keys named on the buttons, whatever the layout.
        const auto keys = stepKeys(); QCOMPARE(editor.findChild<QPushButton*>("frame-next")->toolTip(), QStringLiteral("Image suivante (%1)").arg(keys.forwardLabel)); QCOMPARE(editor.findChild<QPushButton*>("frame-previous")->toolTip(), QStringLiteral("Image précédente (%1)").arg(keys.backLabel));
        const auto press = [&](Qt::Key key) { int found = 0; for (auto* shortcut : editor.findChildren<QShortcut*>()) if (shortcut->key() == QKeySequence(key)) { ++found; emit shortcut->activated(); } return found; };
        QCOMPARE(press(keys.forward), 1); QTRY_VERIFY_WITH_TIMEOUT(!player->snapshot().loading && player->snapshot().positionMs == 1000 + frame, 3000);
        QCOMPARE(press(keys.back), 1); QTRY_VERIFY_WITH_TIMEOUT(!player->snapshot().loading && player->snapshot().positionMs == 1000, 3000);
        QCOMPARE(press(Qt::Key_Comma), 0); QCOMPARE(press(Qt::Key_Semicolon), 0);
        player->seek(2000); QTRY_VERIFY_WITH_TIMEOUT(!player->snapshot().loading && player->snapshot().positionMs == 2000, 3000);
        editor.findChild<QPushButton*>("trim-end-here")->click(); QCOMPARE(end->value(), 2.0); QCOMPARE(editor.currentEdit().startMs, qint64(1000)); QCOMPARE(editor.currentEdit().endMs, qint64(2000));
        // Ratio tiles fill in the crop that already exists; "Entier" gives the whole image back.
        editor.findChild<QPushButton*>("crop-ratio-3")->click(); QCOMPARE(editor.currentEdit().crop, QRect(64, 0, 192, 192));
        editor.findChild<QPushButton*>("crop-ratio-0")->click(); QCOMPARE(editor.currentEdit().crop, QRect(QPoint(), m_info.size));
        QVERIFY(editor.grab().save(previewPath("editor-trimmed.png"))); editor.suspend();
    }
    void cancellationRemovesTemporaryOutputAndReportsIt() {
        ClipExporter exporter; QSignalSpy cancelled(&exporter, &ClipExporter::cancelled);
        QString error; const auto path = m_directory.filePath("cancelled.mp4");
        QVERIFY2(exporter.start(m_info, defaultEdit(m_info), path, error, {"libopenh264"}), qPrintable(error)); exporter.cancel();
        QTRY_COMPARE_WITH_TIMEOUT(cancelled.size(), 1, 3000); QVERIFY(!QFile::exists(path));
        QVERIFY(QDir(m_directory.path()).entryList({"*.part"}, QDir::Files | QDir::Hidden).isEmpty());
    }
    void sizedExportsRespectTheLimitMixAudioKeepFpsAndSupportAv1TwoPasses() {
        auto edit = defaultEdit(m_info); edit.startMs = 400; edit.endMs = 2400; edit.crop = {80, 48, 160, 96}; edit.tracks[0].volume = 0.5; edit.tracks[2].muted = true;
        ClipExportOptions options; options.maxBytes = 75000; options.tryCopyVideo = false; options.autoResize = false;
        for (const auto& codec : {QString("h264"), QString("av1")}) {
            options.codec = codec; const auto path = exported(edit, "sized-" + codec + ".discord.mp4", options, codec == "av1" ? QStringList{"libsvtav1"} : QStringList{"libopenh264"}); QVERIFY(!path.isEmpty()); QVERIFY(QFileInfo(path).size() <= options.maxBytes);
            ClipReader reader(path, false); QCOMPARE(reader.info().size, QSize(160, 96)); QVERIFY(qAbs(reader.info().durationMs - 2000) <= 60); QVERIFY(qAbs(reader.info().fps - 30) < 0.1); QCOMPARE(reader.info().audio.size(), 1); QCOMPARE(reader.info().videoCodec, codec);
            const auto audio = samples(reader, defaultEdit(reader.info()).tracks); QVERIFY(qAbs(amplitude(audio, 330) - 0.06) < 0.018); QVERIFY(qAbs(amplitude(audio, 440) - 0.12) < 0.018); QVERIFY(amplitude(audio, 550) < 0.005);
        }
        QCOMPARE(digest(m_source), m_digest); QVERIFY(QDir(m_directory.path()).entryList({".clipsapp-pass-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    }
    void underLimitVideoIsRemuxedWithoutQualityLossAndSizedCancellationCleansFiles() {
        ClipExportOptions options; options.maxBytes = 2000000;
        const auto path = exported(defaultEdit(m_info), "already-small.discord.mp4", options); QVERIFY(!path.isEmpty());
        const auto packetHash = [](const QString& file, bool audio = false) {
            QProcess process; process.start(QDir(QCoreApplication::applicationDirPath()).filePath("ffmpeg.exe"), {"-nostdin", "-v", "error", "-i", file, "-map", audio ? "0:a:0" : "0:v:0", "-c", "copy", "-f", "hash", "-hash", "sha256", "pipe:1"});
            if (!process.waitForFinished(5000) || process.exitCode()) return QByteArray{}; return process.readAllStandardOutput();
        };
        const auto originalHash = packetHash(m_source); QVERIFY(!originalHash.isEmpty()); QCOMPARE(packetHash(path), originalHash);
        ClipReader single(path, false, true); const auto singleInfo = single.info(); ClipExporter copy; QSignalSpy copied(&copy, &ClipExporter::completed); QString copyError; const auto copiedPath = m_directory.filePath("small-again.discord.mp4");
        QVERIFY2(copy.start(singleInfo, defaultEdit(singleInfo), copiedPath, copyError, {"libopenh264"}, options), qPrintable(copyError)); QTRY_COMPARE_WITH_TIMEOUT(copied.size(), 1, 5000); QCOMPARE(packetHash(copiedPath), originalHash); QCOMPARE(packetHash(copiedPath, true), packetHash(path, true));
        ClipExporter exporter; QSignalSpy cancelled(&exporter, &ClipExporter::cancelled); QString error; options.maxBytes = 75000; options.codec = "av1"; options.tryCopyVideo = false;
        const auto cancelledPath = m_directory.filePath("sized-cancelled.discord.mp4"); QVERIFY2(exporter.start(m_info, defaultEdit(m_info), cancelledPath, error, {"libsvtav1"}, options), qPrintable(error)); exporter.cancel();
        QTRY_COMPARE_WITH_TIMEOUT(cancelled.size(), 1, 3000); QVERIFY(!QFile::exists(cancelledPath)); QVERIFY(QDir(m_directory.path()).entryList({".clipsapp-pass-*"}, QDir::Dirs | QDir::Hidden).isEmpty()); QCOMPARE(digest(m_source), m_digest);
    }
    void editorExportCopiesTheVideoFromAKeyframeAndTheTracksLeftAsTheyAre() {
        // The index lists the pictures a copy can start on, from the first one.
        QVERIFY(m_info.keyframesUs.size() >= 2); QCOMPARE(m_info.keyframesUs.first(), 0); const qint64 key = m_info.keyframesUs[1];
        QVERIFY2(key > 0 && key < m_info.durationMs * 1000 - 1000000, qPrintable(QString::number(key)));
        auto edit = defaultEdit(m_info); edit.separateTracks = true; edit.startMs = key / 1000 + 400; edit.endMs = m_info.durationMs - 100;
        auto plan = planEditorExport(m_info, edit, false);
        QVERIFY(plan.copyVideo); QVERIFY(plan.startMoves); QCOMPARE(plan.startUs, key); QCOMPARE(plan.copiedTracks.size(), 3);
        // From anywhere but such a picture, a copied track would carry the seconds before the start: the sound is encoded too.
        plan = planEditorExport(m_info, edit, true); QVERIFY(!plan.copyVideo); QVERIFY(plan.startMoves); QCOMPARE(plan.startUs, edit.startMs * 1000); QVERIFY(plan.copiedTracks.isEmpty());
        auto croppedOnKey = edit; croppedOnKey.startMs = key / 1000; croppedOnKey.crop = QRect(0, 0, 160, 96); plan = planEditorExport(m_info, croppedOnKey, false); QVERIFY(!plan.copyVideo); QCOMPARE(plan.copiedTracks.size(), 3);
        auto onKey = edit; onKey.startMs = key / 1000; plan = planEditorExport(m_info, onKey, false); QVERIFY(plan.copyVideo); QVERIFY(!plan.startMoves); QCOMPARE(plan.startUs, key);
        auto cropped = edit; cropped.crop = QRect(0, 0, 160, 96); plan = planEditorExport(m_info, cropped, false); QVERIFY(!plan.copyVideo); QVERIFY(!plan.startMoves);
        auto louder = edit; louder.tracks[0].volume = 1.5; QCOMPARE(planEditorExport(m_info, louder, false).copiedTracks, (QList<int>{edit.tracks[1].stream, edit.tracks[2].stream}));
        auto mixed = edit; mixed.separateTracks = false; QVERIFY(planEditorExport(m_info, mixed, false).copiedTracks.isEmpty());
        mixed.tracks[1].muted = mixed.tracks[2].muted = true; QCOMPARE(planEditorExport(m_info, mixed, false).copiedTracks, QList<int>{edit.tracks[0].stream});
        auto other = m_info; other.videoCodec = "vp9"; QVERIFY(!planEditorExport(other, edit, false).copyVideo);
        QCOMPARE(qualityEncoders("hevc").first(), QStringLiteral("hevc_nvenc")); QCOMPARE(qualityEncoders("h264").last(), QStringLiteral("libopenh264")); QVERIFY(qualityEncoders("av1").contains("h264_qsv"));

        // Without loss: the packets of the picture and of every track are those of the original, from the picture before the start.
        const auto sourceVideo = packetSums(m_source, "v:0"); QVERIFY(!sourceVideo.isEmpty());
        ClipExportOptions options; options.keepQuality = true;
        const auto lossless = exported(edit, "lossless.mp4", options); QVERIFY(!lossless.isEmpty());
        qint64 firstPts = -1; const auto video = packetSums(lossless, "v:0", &firstPts); QVERIFY(!video.isEmpty());
        const auto at = sourceVideo.indexOf(video.first()); QCOMPARE(at, int(qRound(key / 1000000.0 * m_info.fps))); QCOMPARE(sourceVideo.mid(at, video.size()), video); QCOMPARE(firstPts, 0);
        for (int track = 0; track < 3; ++track) {
            qint64 audioStart = 0; const auto source = packetSums(m_source, QString("a:%1").arg(track)), copied = packetSums(lossless, QString("a:%1").arg(track), &audioStart); QVERIFY(!copied.isEmpty());
            const auto from = source.indexOf(copied.first()); QVERIFY(from >= 0); QCOMPARE(source.mid(from, copied.size()), copied);
            // At most one packet of sound before the picture, as any encoder leaves: never seconds hidden at the start.
            QVERIFY2(audioStart > -2048, qPrintable(QString::number(audioStart)));
        }
        ClipReader losslessReader(lossless, false); const auto losslessInfo = losslessReader.info(); QCOMPARE(losslessInfo.videoCodec, QStringLiteral("h264")); QCOMPARE(losslessInfo.audio.size(), 3);
        QVERIFY2(std::abs(losslessInfo.durationMs - (edit.endMs - key / 1000)) < 80, qPrintable(QString::number(losslessInfo.durationMs)));
        QCOMPARE(losslessInfo.audio[1].name, m_info.audio[1].name); losslessReader.readUntil(300, m_stop); QVERIFY(!losslessReader.frameAt(0).isNull());

        // To the frame: the picture and the sound are encoded again from the chosen start.
        options.exactStart = true; const auto exact = exported(edit, "exact.mp4", options); QVERIFY(!exact.isEmpty());
        const auto encoded = packetSums(exact, "v:0"); QVERIFY(!encoded.isEmpty()); QCOMPARE(sourceVideo.indexOf(encoded.first()), -1);
        ClipReader exactReader(exact, false); QVERIFY2(std::abs(exactReader.info().durationMs - (edit.endMs - edit.startMs)) < 80, qPrintable(QString::number(exactReader.info().durationMs)));
        qint64 exactAudioStart = 0; const auto encodedSound = packetSums(exact, "a:0", &exactAudioStart); QVERIFY(!encodedSound.isEmpty()); QVERIFY(!packetSums(m_source, "a:0").contains(encodedSound[encodedSound.size() / 2]));
        QVERIFY2(exactAudioStart > -2048, qPrintable(QString::number(exactAudioStart)));
        QCOMPARE(digest(m_source), m_digest);

        // The editor says what will be written. It always cuts to the frame: a start no copy can begin on is encoded again.
        ClipEditor editor; editor.setAttribute(Qt::WA_DontShowOnScreen); editor.resize(1050, 740); editor.show(); editor.openClip(m_source);
        auto* start = editor.findChild<QDoubleSpinBox*>("trim-start"); QTRY_VERIFY_WITH_TIMEOUT(start->isEnabled(), 5000);
        auto* summary = editor.findChild<QLabel*>("export-cut-summary"); QVERIFY(summary); QVERIFY(!editor.findChild<QWidget*>("export-cut-mode"));
        QVERIFY2(summary->text().contains(QStringLiteral("copiée telle quelle")), qPrintable(summary->text()));
        start->setValue(edit.startMs / 1000.0); QVERIFY2(summary->text().contains(QStringLiteral("image près")), qPrintable(summary->text()));
        auto* width = editor.findChild<QSpinBox*>("crop-width"); width->setValue(160); QVERIFY(summary->isHidden()); width->setValue(320); QVERIFY(summary->isVisible());
        auto* exporter = editor.findChild<ClipExporter*>(); QSignalSpy done(exporter, &ClipExporter::completed); QString error;
        const auto fromEditor = m_directory.filePath("lossless-editor.mp4"); QVERIFY2(editor.exportTo(fromEditor, error), qPrintable(error)); QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 15000);
        const auto editorVideo = packetSums(fromEditor, "v:0"); QVERIFY(!editorVideo.isEmpty()); QCOMPARE(sourceVideo.indexOf(editorVideo.first()), -1);
        { const auto made = editor.currentEdit(); ClipReader fromEditorReader(fromEditor, false); QVERIFY2(std::abs(fromEditorReader.info().durationMs - (made.endMs - made.startMs)) < 80, qPrintable(QString::number(fromEditorReader.info().durationMs))); }
        editor.suspend();
        QVERIFY(copyStartsCleanly(m_source, key)); QVERIFY(!copyStartsCleanly(m_source, key + 400000));
    }
    void editorExportEncodesWhenTheIndexCannotSayWhereAGroupStarts() {
        // Pictures reordered in a hierarchy, with groups that lean on the previous one: the index dates the
        // groups where they are decoded, by a delay that changes from one to the next.
        const auto reordered = m_directory.filePath("reordered.mp4"); QProcess process;
        process.start(QDir(QCoreApplication::applicationDirPath()).filePath("ffmpeg.exe"), {"-nostdin", "-v", "error", "-f", "lavfi", "-i", "testsrc2=size=320x192:rate=30", "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000",
            "-t", "4", "-map", "0", "-map", "1", "-c:v", "libkvazaar", "-kvazaar-params", "preset=ultrafast,gop=8,period=32", "-tag:v", "hvc1", "-c:a", "aac", reordered});
        QVERIFY(process.waitForFinished(30000)); QVERIFY2(process.exitCode() == 0, process.readAllStandardError().constData());
        ClipReader reader(reordered, false); const auto info = reader.info(); QVERIFY(info.keyframesUs.size() >= 3);
        auto edit = defaultEdit(info); edit.startMs = info.keyframesUs[1] / 1000 + 300; edit.endMs = info.durationMs - 200;
        const auto plan = planEditorExport(info, edit, false); QVERIFY(plan.copyVideo); QVERIFY(!copyStartsCleanly(reordered, plan.startUs));
        ClipExporter exporter; QSignalSpy done(&exporter, &ClipExporter::completed), failed(&exporter, &ClipExporter::failed); QString error; ClipExportOptions options; options.keepQuality = true;
        const auto path = m_directory.filePath("reordered-export.mp4"); QVERIFY2(exporter.start(info, edit, path, error, {"libopenh264"}, options), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(!done.isEmpty() || !failed.isEmpty(), 30000); QVERIFY2(failed.isEmpty(), failed.isEmpty() ? "" : qPrintable(failed.first().first().toString()));
        // Encoded from the chosen frame rather than copied from a wrong one.
        ClipReader result(path, false); QVERIFY2(std::abs(result.info().durationMs - (edit.endMs - edit.startMs)) < 80, qPrintable(QString::number(result.info().durationMs))); QCOMPARE(result.info().videoCodec, QStringLiteral("h264"));
    }
    void lightenedExportWeighsLessAndGivesWayToTheCopyWhenItGainsTooLittle() {
        // What the video spends at its busiest comes from the index: never less than its average.
        QVERIFY2(m_info.videoPeakBitrate > 0 && m_info.videoPeakBitrate >= m_info.videoBitrate * 9 / 10, qPrintable(QStringLiteral("%1 / %2").arg(m_info.videoPeakBitrate).arg(m_info.videoBitrate)));
        QVERIFY(canLighten(m_info)); auto other = m_info; other.videoCodec = "vp9"; QVERIFY(!canLighten(other));
        const qint64 key = m_info.keyframesUs[1], bytes = QFileInfo(m_source).size();
        auto edit = defaultEdit(m_info); edit.separateTracks = true; edit.startMs = key / 1000 + 400; edit.endMs = m_info.durationMs - 100;
        // An encoding never spends more than the original at its busiest, and less for a part of the image.
        QCOMPARE(videoCeiling(m_info, edit, bytes), std::max<qint64>(250000, std::max(m_info.videoPeakBitrate, m_info.videoBitrate)));
        auto heavy = m_info; heavy.videoBitrate = heavy.videoPeakBitrate = 8000000; QCOMPARE(videoCeiling(heavy, edit, bytes), qint64(8000000));
        auto cropped = edit; cropped.crop = QRect(0, 0, 160, 96); QVERIFY(videoCeiling(heavy, cropped, bytes) < videoCeiling(heavy, edit, bytes));
        auto unknown = m_info; unknown.videoBitrate = unknown.videoPeakBitrate = 0; QVERIFY(videoCeiling(unknown, edit, bytes) > bytes * 8000 / m_info.durationMs);
        // Lightened, the video is encoded from the chosen frame whatever a copy could do; a track left as it sounds is copied only from a picture a copy starts on.
        auto plan = planEditorExport(m_info, edit, false, true); QVERIFY(!plan.copyVideo); QVERIFY(!plan.startMoves); QCOMPARE(plan.startUs, edit.startMs * 1000); QVERIFY(plan.copiedTracks.isEmpty());
        auto onKey = edit; onKey.startMs = key / 1000; plan = planEditorExport(m_info, onKey, false, true); QVERIFY(!plan.copyVideo); QCOMPARE(plan.copiedTracks.size(), 3);
        const auto run = [&](const ClipInfo& info, const QString& name, ClipExporter::Outcome expected, qint64* plain = nullptr) -> QString {
            ClipExporter exporter; QSignalSpy done(&exporter, &ClipExporter::completed), failed(&exporter, &ClipExporter::failed); QString error; ClipExportOptions options; options.keepQuality = true; options.lighten = true;
            const auto path = m_directory.filePath(name); if (!exporter.start(info, edit, path, error, {"libopenh264"}, options)) { QTest::qFail(qPrintable(error), __FILE__, __LINE__); return {}; }
            QElapsedTimer timeout; timeout.start(); while (done.isEmpty() && failed.isEmpty() && timeout.elapsed() < 30000) QTest::qWait(20);
            if (done.isEmpty()) { QTest::qFail(qPrintable(failed.isEmpty() ? QString("Export timed out") : failed.first().first().toString()), __FILE__, __LINE__); return {}; }
            if (exporter.outcome() != expected) { QTest::qFail(qPrintable(QStringLiteral("outcome %1").arg(int(exporter.outcome()))), __FILE__, __LINE__); return {}; }
            if (plain) *plain = exporter.plainVideoBytes();
            return path;
        };
        // A clip recorded far above what it needs: the lightened file is kept, encoded again from the chosen frame, well under the copy.
        qint64 plain = 0;
        const auto light = run(heavy, "lightened.mp4", ClipExporter::Outcome::Lightened, &plain); QVERIFY(!light.isEmpty());
        QVERIFY2(plain > 0 && QFileInfo(light).size() <= 0.85 * plain, qPrintable(QStringLiteral("%1 / %2").arg(QFileInfo(light).size()).arg(plain)));
        const auto sourceVideo = packetSums(m_source, "v:0"); const auto lightVideo = packetSums(light, "v:0"); QVERIFY(!lightVideo.isEmpty()); QCOMPARE(sourceVideo.indexOf(lightVideo.first()), -1);
        ClipReader lightReader(light, false); QVERIFY2(std::abs(lightReader.info().durationMs - (edit.endMs - edit.startMs)) < 80, qPrintable(QString::number(lightReader.info().durationMs))); QCOMPARE(lightReader.info().audio.size(), 3);
        // A clip already at its useful weight: lightening it would gain next to nothing, and it is exported without loss, as without the option.
        auto lean = m_info; lean.videoBitrate = lean.videoPeakBitrate = 20000;
        const auto kept = run(lean, "already-light.mp4", ClipExporter::Outcome::AlreadyLight); QVERIFY(!kept.isEmpty());
        const auto keptVideo = packetSums(kept, "v:0"); QVERIFY(!keptVideo.isEmpty()); const auto at = sourceVideo.indexOf(keptVideo.first());
        QCOMPARE(at, int(qRound(key / 1000000.0 * m_info.fps))); QCOMPARE(sourceVideo.mid(at, keptVideo.size()), keptVideo);
        // Cropped, there is no copy to fall back on: the lightened file is kept whatever it weighs.
        edit = cropped; const auto framed = run(lean, "lightened-cropped.mp4", ClipExporter::Outcome::Lightened); QVERIFY(!framed.isEmpty());
        ClipReader framedReader(framed, false); QCOMPARE(framedReader.info().size, QSize(160, 96));
        QCOMPARE(digest(m_source), m_digest);

        // The editor offers the choice, says what it does, keeps it from one clip to the next, and exports that way.
        ClipEditor editor; editor.setAttribute(Qt::WA_DontShowOnScreen); editor.resize(1050, 740); editor.show(); editor.openClip(m_source);
        auto* start = editor.findChild<QDoubleSpinBox*>("trim-start"); QTRY_VERIFY_WITH_TIMEOUT(start->isEnabled(), 5000);
        auto* weight = editor.findChild<Segmented*>("export-weight"); auto* said = editor.findChild<QLabel*>("export-weight-summary"); auto* summary = editor.findChild<QLabel*>("export-cut-summary");
        QVERIFY(weight); QVERIFY(said); QVERIFY(weight->isEnabled()); QCOMPARE(weight->currentIndex(), 0); QVERIFY(said->isHidden()); QVERIFY2(weight->toolTip().contains(QStringLiteral("rien ne se voit")), qPrintable(weight->toolTip()));
        start->setValue((key / 1000 + 400) / 1000.0);
        QSignalSpy chosen(&editor, &ClipEditor::lightenChosen); weight->setCurrentIndex(1); QCOMPARE(chosen.size(), 1); QCOMPARE(chosen.first().first().toBool(), true);
        QVERIFY2(summary->text().contains(QStringLiteral("image choisie")), qPrintable(summary->text())); QVERIFY(said->isVisible()); QVERIFY2(said->text().contains(QStringLiteral("plutôt qu'en qualité maximale")), qPrintable(said->text()));
        auto* exporter = editor.findChild<ClipExporter*>(); QSignalSpy done(exporter, &ClipExporter::completed), failed(exporter, &ClipExporter::failed); QString error;
        const auto fromEditor = m_directory.filePath("lightened-editor.mp4"); QVERIFY2(editor.exportTo(fromEditor, error), qPrintable(error)); QTRY_VERIFY_WITH_TIMEOUT(!done.isEmpty() || !failed.isEmpty(), 60000); QVERIFY2(failed.isEmpty(), failed.isEmpty() ? "" : qPrintable(failed.first().first().toString()));
        QVERIFY(exporter->outcome() == ClipExporter::Outcome::Lightened || exporter->outcome() == ClipExporter::Outcome::AlreadyLight); QVERIFY(QFileInfo(fromEditor).size() > 0);
        if (auto* dialog = editor.findChild<QDialog*>("export-dialog")) dialog->accept();
        // Exported one way, the same edit may be exported the other way.
        auto* button = editor.findChild<QPushButton*>("export-clip"); QTRY_VERIFY(!exporter->running()); QVERIFY(!button->isEnabled()); weight->setCurrentIndex(0); QVERIFY(button->isEnabled());
        editor.setLighten(true); QCOMPARE(weight->currentIndex(), 1); QCOMPARE(chosen.size(), 2);
        editor.suspend();
    }
    // What exports the clip follows the height of the window, and compressing is one way of exporting it.
    void placesTheExportByTheWindowAndCompressesFromIt() {
        ClipEditor editor; editor.resize(1100, 950); editor.show(); QVERIFY(QTest::qWaitForWindowExposed(&editor)); editor.openClip(m_source); QTRY_VERIFY_WITH_TIMEOUT(editor.ready(), 5000);
        auto* format = editor.findChild<Segmented*>("export-format"); auto* weight = editor.findChild<Segmented*>("export-weight"); auto* button = editor.findChild<QPushButton*>("export-clip"); auto* foot = editor.findChild<QWidget*>("inspectorFooter");
        QVERIFY(format); QVERIFY(weight); QVERIFY(button); QVERIFY(foot); QVERIFY(!editor.findChild<QPushButton*>("compress-editor")->isVisible()); QVERIFY(!editor.findChild<QCheckBox*>("export-compress"));
        QTRY_VERIFY(foot->isAncestorOf(format)); QVERIFY(foot->isAncestorOf(weight)); QVERIFY(foot->isAncestorOf(button)); QTRY_VERIFY(button->isVisible() && format->isVisible());
        QTest::qWait(60); editor.grab().save(previewPath("editor-export-foot.png"));
        // A low window keeps the pages of the side: what exports goes back to the bar of the title.
        editor.resize(1500, 600); QTRY_VERIFY(!foot->isAncestorOf(format)); QVERIFY(!foot->isAncestorOf(button)); QTRY_VERIFY(button->isVisible()); QTest::qWait(60); editor.grab().save(previewPath("editor-export-title.png"));
        editor.resize(1100, 950); QTRY_VERIFY(foot->isAncestorOf(format));
        // The three weights keep their whole names, in the narrower side of a smaller window too.
        for (const int width : {1500, 1100}) { editor.resize(width, 950); QTest::qWait(120); for (auto* option : weight->findChildren<QPushButton*>()) QVERIFY2(option->width() >= option->sizeHint().width(), qPrintable(QStringLiteral("%1 : %2 < %3").arg(option->text()).arg(option->width()).arg(option->sizeHint().width()))); }
        editor.resize(1500, 950); QTest::qWait(60);
        // Nothing was changed: a clip cannot be exported at its weight, but it can be compressed.
        QSignalSpy kept(&editor, &ClipEditor::lightenChosen); weight->setCurrentIndex(1); QCOMPARE(kept.size(), 1);
        weight->setCurrentIndex(0); QCOMPARE(kept.size(), 2); QVERIFY(!button->isEnabled());
        weight->setCurrentIndex(2); QCOMPARE(kept.size(), 2); QVERIFY(format->isEnabled()); QVERIFY(button->isEnabled()); QCOMPARE(button->text(), QStringLiteral("Exporter le clip"));
        QTest::qWait(60); editor.grab().save(previewPath("editor-export-compress.png"));
        QSignalSpy compression(&editor, &ClipEditor::discordRequested); button->click(); QCOMPARE(compression.size(), 1);
        // A GIF has no weight: the export makes the GIF, and the clip finds its choice again.
        format->setCurrentIndex(1); QVERIFY(!weight->isVisible()); QCOMPARE(button->text(), QStringLiteral("Exporter le GIF")); format->setCurrentIndex(0); QCOMPARE(weight->currentIndex(), 2); QVERIFY(button->isEnabled());
        weight->setCurrentIndex(0); QVERIFY(!button->isEnabled()); button->click(); QCOMPARE(compression.size(), 1); weight->setCurrentIndex(2);
        // Leaving while the clip plays never waits for what the reading holds, and the clip opens again at once.
        auto* player = editor.findChild<ClipPlayer*>(); player->setVolume(0); editor.findChild<QPushButton*>("play-pause")->click(); QTRY_VERIFY_WITH_TIMEOUT(player->snapshot().playing, 3000); QTest::qWait(300);
        editor.findChild<QPushButton*>("editor-back")->click(); QVERIFY(!player->snapshot().loaded); QTRY_VERIFY_WITH_TIMEOUT(player->idle(), 5000);
        editor.release(); editor.openClip(m_source); QTRY_VERIFY_WITH_TIMEOUT(player->snapshot().loaded, 5000); QCOMPARE(weight->currentIndex(), 0); editor.suspend(); QVERIFY(player->idle());
    }
    // The selection leaves by its bar as by its rows, and what would not play on Discord is named.
    void dragsTheSelectionByItsBarAndNamesTheClipsThatWouldNotPlay() {
        QTemporaryDir directory; const auto clips = directory.filePath("clips"); QVERIFY(QDir().mkpath(clips)); const auto plain = QDir(clips).filePath("Clip ordinaire.mp4"); QVERIFY(QFile::copy(m_source, plain));
        QStringList others; for (const auto& name : {"Premier autre format", "Second autre format"}) { const auto path = QDir(clips).filePath(QString::fromLatin1(name) + ".mp4"); QProcess maker; maker.start(QDir(QCoreApplication::applicationDirPath()).filePath("ffmpeg.exe"), {"-nostdin", "-v", "error", "-y", "-f", "lavfi", "-i", "color=c=gray:s=320x192:r=30:d=1", "-c:v", "mpeg4", path}); QVERIFY(maker.waitForFinished(15000)); QCOMPARE(maker.exitCode(), 0); others.append(path); }
        ConfigStore store(directory.filePath("config")); auto config = AppConfig::defaults(); config.libraryPath = clips; config.clipSavedSound = false; config.clipSavedNotification = false; QString error; QVERIFY(store.save(config, error));
        MainWindow window(directory.filePath("config")); window.setAttribute(Qt::WA_DontShowOnScreen); window.show(); auto* list = window.findChild<ClipListView*>("clip-library"); QTRY_COMPARE_WITH_TIMEOUT(clipPaths(list).size(), 3, 5000);
        QList<QUrl> carried; int drags = 0; list->setFileDrag([&](QWidget*, const QList<QUrl>& urls) { carried = urls; ++drags; return true; });
        list->selectPaths({plain, others[0], others[1]}); auto* bar = window.findChild<QWidget*>("library-selection-bar"); QVERIFY(bar->isVisible());
        const auto mouse = [&](QEvent::Type type, const QPoint& at, Qt::MouseButton button, Qt::MouseButtons held) { QMouseEvent event(type, QPointF(at), QPointF(bar->mapToGlobal(at)), button, held, Qt::NoModifier); QCoreApplication::sendEvent(bar, &event); };
        // A click on the bar, or a move too short to be a drag, carries nothing.
        mouse(QEvent::MouseButtonPress, {300, 28}, Qt::LeftButton, Qt::LeftButton); mouse(QEvent::MouseMove, {301, 28}, Qt::NoButton, Qt::LeftButton); mouse(QEvent::MouseButtonRelease, {301, 28}, Qt::LeftButton, Qt::NoButton); QCOMPARE(drags, 0);
        mouse(QEvent::MouseMove, {340, 28}, Qt::NoButton, Qt::NoButton); QCOMPARE(drags, 0);
        // Held and moved, it carries the whole selection, once.
        mouse(QEvent::MouseButtonPress, {300, 28}, Qt::LeftButton, Qt::LeftButton); mouse(QEvent::MouseMove, {340, 28}, Qt::NoButton, Qt::LeftButton); mouse(QEvent::MouseMove, {380, 28}, Qt::NoButton, Qt::LeftButton); mouse(QEvent::MouseButtonRelease, {380, 28}, Qt::LeftButton, Qt::NoButton);
        QCOMPARE(drags, 1); QCOMPARE(carried.size(), 3);
        // The warning names the two clips concerned, and only them, then leaves by itself.
        const auto toast = [&] { QWidget* last = nullptr; for (auto* candidate : window.findChildren<QWidget*>("toast")) if (candidate->isVisible() && candidate->findChild<QLabel*>("toast-title")->text().contains("H.264")) last = candidate; return last; };
        auto* warning = toast(); QVERIFY(warning); QCOMPARE(warning->findChild<QLabel*>("toast-title")->text(), QStringLiteral("2 clips ne sont pas en H.264")); const auto said = warning->findChild<QLabel*>("toast-text")->text();
        QVERIFY2(said.contains("Premier autre format") && said.contains("Second autre format") && said.contains("MPEG4") && !said.contains("Clip ordinaire"), qPrintable(said));
        auto* leaving = warning->findChild<QTimer*>(); QVERIFY(leaving); QVERIFY(leaving->isActive()); QCOMPARE(leaving->interval(), 15000); QVERIFY(warning->grab().save(previewPath("lab-share-warning.png")));
        // One clip among several is said to be one of the selection.
        list->selectPaths({plain, others[0]}); emit list->fileDragStarted(2, 0); bool found = false; for (auto* candidate : window.findChildren<QWidget*>("toast")) found |= candidate->findChild<QLabel*>("toast-title")->text() == QStringLiteral("Un clip de la sélection est en MPEG4"); QVERIFY(found);
    }
    // The window opens at the height of that layout, whatever the clip that is opened in it.
    void opensTheWindowAtTheHeightOfItsUsualLayout() {
        QTemporaryDir directory; const auto clip = directory.filePath("clip.mp4"); QVERIFY(QFile::copy(m_source, clip));
        ConfigStore store(directory.filePath("config")); auto config = AppConfig::defaults(); config.libraryPath = directory.path(); config.clipSavedSound = false; config.clipSavedNotification = false; QString error; QVERIFY(store.save(config, error));
        MainWindow window(directory.filePath("config")); window.setAttribute(Qt::WA_DontShowOnScreen); window.show(); QVERIFY(window.height() > 820);
        auto* library = window.findChild<ClipListView*>("clip-library"); QTRY_COMPARE_WITH_TIMEOUT(clipPaths(library), QStringList{clip}, 3000); emit library->openRequested(clip);
        auto* editor = window.findChild<ClipEditor*>(); QTRY_VERIFY_WITH_TIMEOUT(editor->ready(), 5000);
        auto* foot = editor->findChild<QWidget*>("inspectorFooter"); auto* format = editor->findChild<Segmented*>("export-format"); auto* button = editor->findChild<QPushButton*>("export-clip");
        auto* bar=editor->findChild<QWidget*>("editor-back")->parentWidget();
        auto* share=editor->findChild<QWidget*>("editor-discord");
        QVERIFY(foot && share && editor->width()>=1260);
        QTRY_VERIFY_WITH_TIMEOUT(bar->isAncestorOf(format) && bar->isAncestorOf(button) && bar->isAncestorOf(share), 3000);
        QVERIFY(share->isVisible() && share->geometry().right()<button->geometry().left());
        editor->suspend();
    }
    // What the noise reduction reads in a track before cleaning it.
    void findsTheHumOfTheMainsAndTheSilencesOfATrack() {
        const auto track = [](double mains, double hum, bool sameEars) {
            QRandomGenerator random(7); std::vector<qint16> stereo(size_t(48000 * 8) * 2);
            for (size_t frame = 0; frame < stereo.size() / 2; ++frame) {
                const double line = hum * std::sin(2 * 3.141592653589793 * mains * double(frame) / 48000) + hum / 3 * std::sin(4 * 3.141592653589793 * mains * double(frame) / 48000);
                stereo[frame * 2] = qint16(line + random.bounded(-40, 41)); stereo[frame * 2 + 1] = sameEars ? stereo[frame * 2] : qint16(line / 2 + random.bounded(-900, 901));
            }
            return stereo;
        };
        auto heard = track(50, 500, true); auto traits = soundTraits(heard.data(), qint64(heard.size() / 2));
        QVERIFY(traits.sameChannels); QCOMPARE(traits.mainsHz, 50); QVERIFY(traits.humHz.contains(50)); QVERIFY(traits.humHz.contains(100)); QVERIFY(humFilter(traits).contains("bandreject=f=50:"));
        heard = track(60, 500, true); traits = soundTraits(heard.data(), qint64(heard.size() / 2)); QCOMPARE(traits.mainsHz, 60); QVERIFY(traits.humHz.contains(120));
        // Nothing to take out of a track without a hum: its sound is left alone.
        heard = track(50, 0, true); traits = soundTraits(heard.data(), qint64(heard.size() / 2)); QVERIFY(traits.humHz.isEmpty()); QVERIFY(humFilter(traits).isEmpty());
        heard = track(50, 0, false); QVERIFY(!soundTraits(heard.data(), qint64(heard.size() / 2)).sameChannels);
        // The silences are told from the voice, wherever the two are in level.
        std::vector<qint16> speech(48000 * 4); QRandomGenerator random(3);
        for (size_t at = 0; at < speech.size(); ++at) speech[at] = qint16(random.bounded(-8, 9) + (at % 48000 < 24000 ? 3000 * std::sin(0.05 * double(at)) : 0));
        const double threshold = silenceThreshold(speech.data(), qint64(speech.size()), 1); QVERIFY2(threshold > 0.002 && threshold < 0.03, qPrintable(QString::number(threshold)));
    }
    // A level for a track, heard before the export, given back at will, and applied once only.
    void reducesTheNoiseOfATrackOnceAndCanGiveItBack() {
        if (!denoiserAvailable()) QSKIP("deep-filter.exe n'est pas à côté des tests.");
        setDenoiseFolder(m_directory.filePath("denoise"));
        // A microphone that hisses and hums at 50 Hz, and a game that plays a tone.
        const auto noisy = m_directory.filePath("Micro bruyant.mp4"); QProcess maker;
        maker.start(QDir(QCoreApplication::applicationDirPath()).filePath("ffmpeg.exe"), {"-nostdin", "-v", "error", "-y", "-f", "lavfi", "-i", "color=c=gray:s=320x192:r=30:d=6",
            "-filter_complex", "anoisesrc=a=0.03:r=48000:d=6[n];sine=f=50:r=48000:d=6,volume=0.6[h];[n][h]amix=inputs=2:normalize=0,aformat=channel_layouts=stereo[m];sine=f=440:r=48000:d=6,aformat=channel_layouts=stereo[g]",
            "-map", "0:v", "-map", "[m]", "-map", "[g]", "-c:v", "libopenh264", "-c:a", "aac", "-b:a", "192k", "-metadata:s:a:0", "handler_name=Micro", "-metadata:s:a:1", "handler_name=Jeu", noisy});
        QVERIFY(maker.waitForFinished(20000)); QVERIFY2(maker.exitCode() == 0, maker.readAllStandardError().constData());
        ClipInfo info; { ClipReader reader(noisy, false); info = reader.info(); } QCOMPARE(info.audio.size(), 2); const int micro = info.audio[0].stream;
        const auto clean = [&](TrackDenoise mode) { TrackDenoiser denoiser; QSignalSpy done(&denoiser, &TrackDenoiser::finished), failed(&denoiser, &TrackDenoiser::failed); denoiser.request(info, micro, mode); QTRY_VERIFY_WITH_TIMEOUT(!done.isEmpty() || !failed.isEmpty(), 40000); QVERIFY2(failed.isEmpty(), failed.isEmpty() ? "" : qPrintable(failed.first().at(3).toString())); };
        const auto level = [&](const QString& path, const QList<TrackEdit>& tracks) { ClipReader reader(path, false); const auto mixed = samples(reader, tracks); double sum = 0; for (const float value : mixed) sum += value * value; return std::sqrt(sum / double(mixed.size())); };
        auto edit = defaultEdit(info); const QList<TrackEdit> rawTrack{edit.tracks[0]}; const double before = level(noisy, rawTrack);
        clean(TrackDenoise::Normal); QVERIFY(denoisedTrackReady(noisy, micro, TrackDenoise::Normal)); QVERIFY(!denoisedTrackReady(noisy, micro, TrackDenoise::Strong));
        DenoisedSound sound; QVERIFY(sound.open(denoisedTrackPath(noisy, micro, TrackDenoise::Normal))); QVERIFY(qAbs(sound.frames() - 48000 * 6) <= 480);
        // The player reads the cleaned sound; the ronflement and the hiss are gone from it, and the other track did not change.
        auto normalTrack = rawTrack; normalTrack[0].denoise = TrackDenoise::Normal; const double normal = level(noisy, normalTrack); QVERIFY2(normal < before / 4, qPrintable(QStringLiteral("%1 -> %2").arg(before).arg(normal)));
        { ClipReader reader(noisy, false); QVERIFY(amplitude(samples(reader, rawTrack), 50) > 8 * amplitude(samples(reader, normalTrack), 50)); }
        clean(TrackDenoise::Strong); auto strongTrack = rawTrack; strongTrack[0].denoise = TrackDenoise::Strong; QVERIFY2(level(noisy, strongTrack) < normal, qPrintable(QString::number(level(noisy, strongTrack))));
        // Kept with the edit, told apart from an edit without it, never copied as it was recorded.
        edit.tracks[0].denoise = TrackDenoise::Normal; edit.separateTracks = true; ClipEdit read; QVERIFY(editFromJson(editToJson(edit), read)); QCOMPARE(int(read.tracks[0].denoise), int(TrackDenoise::Normal)); QVERIFY(sameClipEdits(read, edit)); QVERIFY(!sameClipEdits(edit, defaultEdit(info)));
        { auto plain = editToJson(defaultEdit(info)).value("tracks").toArray().first().toObject(); QVERIFY(!plain.contains("denoise")); }
        QVERIFY(!planEditorExport(info, edit, false).copiedTracks.contains(micro)); QVERIFY(planEditorExport(info, edit, false).copiedTracks.contains(info.audio[1].stream));
        const auto write = [&](const ClipInfo& from, const ClipEdit& what, const QString& name) -> QString { ClipExporter exporter; QSignalSpy done(&exporter, &ClipExporter::completed), failed(&exporter, &ClipExporter::failed); ClipExportOptions keep; keep.keepQuality = true; QString error; const auto path = m_directory.filePath(name);
            if (!exporter.start(from, what, path, error, {"libopenh264"}, keep)) { QTest::qFail(qPrintable(error), __FILE__, __LINE__); return {}; } QElapsedTimer timeout; timeout.start(); while (done.isEmpty() && failed.isEmpty() && timeout.elapsed() < 30000) QTest::qWait(20); return done.isEmpty() ? QString() : path; };
        const auto exportedClip = write(info, edit, "Micro nettoyé.mp4"); QVERIFY(!exportedClip.isEmpty()); ClipInfo cleaned; { ClipReader reader(exportedClip, false); cleaned = reader.info(); }
        // The track copied as it is comes first in the file: each one is found by its name.
        QCOMPARE(cleaned.audio.size(), 2); const int voice = cleaned.audio[0].name == QLatin1String("Micro") ? 0 : 1, game = 1 - voice;
        QCOMPARE(cleaned.audio[voice].name, QString("Micro")); QVERIFY(cleaned.audio[voice].denoised); QVERIFY(!cleaned.audio[game].denoised); QVERIFY(level(exportedClip, {defaultEdit(cleaned).tracks[voice]}) < before / 4);
        // Once only: the exported track cannot be cleaned again, and stays marked when the clip is exported once more.
        auto again = defaultEdit(cleaned); again.tracks[voice].denoise = TrackDenoise::Normal; QVERIFY(!validateEdit(cleaned, again).isEmpty()); again.tracks[voice].denoise = TrackDenoise::None; again.tracks[game].denoise = TrackDenoise::Normal; QVERIFY(validateEdit(cleaned, again).isEmpty());
        auto trimmed = defaultEdit(cleaned); trimmed.endMs = 4000; trimmed.separateTracks = true; const auto second = write(cleaned, trimmed, "Micro nettoyé encore.mp4"); QVERIFY(!second.isEmpty());
        { ClipReader reader(second, false); const auto tracks = reader.info().audio; QCOMPARE(tracks.size(), 2); for (const auto& track : tracks) QCOMPARE(track.denoised, track.name == QLatin1String("Micro")); }
        // In the editor: a level ready is heard at once, « Aucune » gives the track back, another level is made while the export waits.
        ClipEditor editor; editor.resize(1400, 900); editor.openClip(noisy); QTRY_VERIFY_WITH_TIMEOUT(editor.ready(), 5000);
        auto* first = editor.findChild<Segmented*>(QStringLiteral("track-noise-%1").arg(micro)); auto* other = editor.findChild<Segmented*>(QStringLiteral("track-noise-%1").arg(info.audio[1].stream)); QVERIFY(first); QVERIFY(other);
        auto* exportButton = editor.findChild<QPushButton*>("export-clip"); QVERIFY(exportButton);
        editor.findChild<Segmented*>("editor-tabs")->setCurrentIndex(2); editor.show(); QVERIFY(QTest::qWaitForWindowExposed(&editor));
        first->setCurrentIndex(1); QCOMPARE(int(editor.currentEdit().tracks[0].denoise), int(TrackDenoise::Normal)); QVERIFY(exportButton->isEnabled());
        first->setCurrentIndex(2); QCOMPARE(int(editor.currentEdit().tracks[0].denoise), int(TrackDenoise::Strong));
        QTest::qWait(60); editor.grab().save(previewPath("editor-noise-reduction.png"));
        // Every level keeps its whole name, in the narrower side of a small window too.
        editor.resize(1000, 720); QTest::qWait(120); for (auto* level : first->findChildren<QPushButton*>()) QVERIFY2(level->width() >= level->sizeHint().width(), qPrintable(QStringLiteral("%1 : %2 < %3").arg(level->text()).arg(level->width()).arg(level->sizeHint().width())));
        editor.grab().save(previewPath("editor-noise-reduction-small.png")); editor.resize(1400, 900); QTest::qWait(60);
        first->setCurrentIndex(0); QCOMPARE(int(editor.currentEdit().tracks[0].denoise), int(TrackDenoise::None)); QVERIFY(sameClipEdits(editor.currentEdit(), defaultEdit(info)));
        other->setCurrentIndex(1); QCOMPARE(int(editor.currentEdit().tracks[1].denoise), int(TrackDenoise::None)); QVERIFY(!exportButton->isEnabled());
        QTest::qWait(60); editor.grab().save(previewPath("editor-noise-reduction-busy.png"));
        auto* stop = editor.findChild<QPushButton*>(QStringLiteral("track-noise-stop-%1").arg(info.audio[1].stream)); QVERIFY(stop); QVERIFY(!stop->isHidden()); stop->click(); QCOMPARE(other->currentIndex(), 0); QVERIFY(stop->isHidden());
        other->setCurrentIndex(1); QTRY_COMPARE_WITH_TIMEOUT(int(editor.currentEdit().tracks[1].denoise), int(TrackDenoise::Normal), 40000); QVERIFY(exportButton->isEnabled());
        editor.undo(); QCOMPARE(int(editor.currentEdit().tracks[1].denoise), int(TrackDenoise::None)); QCOMPARE(other->currentIndex(), 0);
        // An exported clip says its track was already cleaned, and offers no level for it.
        editor.openClip(exportedClip); QTRY_VERIFY_WITH_TIMEOUT(editor.ready(), 5000);
        auto* doneTrack = editor.findChild<Segmented*>(QStringLiteral("track-noise-%1").arg(cleaned.audio[voice].stream)); QVERIFY(doneTrack); QVERIFY(doneTrack->isHidden());
        QVERIFY(editor.findChild<QLabel*>(QStringLiteral("track-noise-state-%1").arg(cleaned.audio[voice].stream))->text().contains(QStringLiteral("déjà été réduit"))); QVERIFY(!editor.findChild<Segmented*>(QStringLiteral("track-noise-%1").arg(cleaned.audio[game].stream))->isHidden());
        editor.suspend();
    }
    // A passage is removed and the edit is kept from one launch to the next.
    void removesPassagesAndKeepsTheEditFromOneLaunchToTheNext() {
        QVERIFY(m_info.keyframesUs.size() >= 2); const qint64 length = m_info.durationMs, keyUs = m_info.keyframesUs[1], key = keyUs / 1000;
        QVERIFY2(key >= 1000 && key + 300 < length, qPrintable(QStringLiteral("%1 / %2").arg(key).arg(length)));
        // A removed passage leaves two spans, shortens the result, and stays apart from both ends and from the others.
        auto edit = defaultEdit(m_info); edit.separateTracks = true; edit.cuts = {{500, key}};
        QCOMPARE(keptSpans(edit).size(), 2); QCOMPARE(keptDuration(edit), length - (key - 500)); QVERIFY2(validateEdit(m_info, edit).isEmpty(), qPrintable(validateEdit(m_info, edit)));
        auto bad = edit; bad.cuts = {{20, key}}; QVERIFY(!validateEdit(m_info, bad).isEmpty()); bad.cuts = {{500, 900}, {920, key}}; QVERIFY(!validateEdit(m_info, bad).isEmpty()); bad.cuts = {{500, length - 10}}; QVERIFY(!validateEdit(m_info, bad).isEmpty());
        QVERIFY(!sameClipEdits(edit, defaultEdit(m_info)));
        // Kept as it is written, it is read back the same.
        ClipEdit read; QVERIFY(editFromJson(editToJson(edit), read)); QVERIFY(sameClipEdits(read, edit)); QCOMPARE(read.cuts, edit.cuts);
        QVERIFY(!editFromJson(QJsonObject{{"crop", 3}}, read));
        // An edit kept by an earlier trial copy, with its upright frame over a blurred copy, is read as the edit it is without it.
        { auto old = editToJson(edit); old.insert("upright", true); ClipEdit kept; QVERIFY(editFromJson(old, kept)); QVERIFY(sameClipEdits(kept, edit)); }
        // A passage that ends on a picture a copy can start on is removed without loss, and nothing more is kept.
        auto plan = planEditorExport(m_info, edit, false); QVERIFY(plan.copyVideo); QVERIFY(!plan.startMoves); QCOMPARE(plan.parts.size(), 2); QCOMPARE(plan.parts[1].startUs, keyUs); QCOMPARE(plan.extraUs, qint64(0)); QCOMPARE(plan.cutsKept, 0);
        // One that ends before it: a copy starts again on the picture before, which here keeps the passage whole; to the frame, the video is encoded.
        auto loose = edit; loose.cuts = {{300, key - 300}};
        plan = planEditorExport(m_info, loose, false); QVERIFY(plan.copyVideo); QVERIFY(plan.startMoves); QCOMPARE(plan.parts.size(), 1); QCOMPARE(plan.cutsKept, 1); QCOMPARE(plan.extraUs, (key - 300 - 300) * 1000);
        plan = planEditorExport(m_info, loose, true); QVERIFY(!plan.copyVideo); QCOMPARE(plan.parts.size(), 2); QVERIFY(plan.copiedTracks.isEmpty());
        const auto run = [&](const ClipEdit& what, const QString& name, ClipExportOptions options, ClipExporter::Outcome expected) -> QString {
            ClipExporter exporter; QSignalSpy done(&exporter, &ClipExporter::completed), failed(&exporter, &ClipExporter::failed); QString error;
            const auto path = m_directory.filePath(name); if (!exporter.start(m_info, what, path, error, {"libopenh264"}, options)) { QTest::qFail(qPrintable(error), __FILE__, __LINE__); return {}; }
            QElapsedTimer timeout; timeout.start(); while (done.isEmpty() && failed.isEmpty() && timeout.elapsed() < 30000) QTest::qWait(20);
            if (done.isEmpty()) { QTest::qFail(qPrintable(failed.isEmpty() ? QString("Export timed out") : failed.first().first().toString()), __FILE__, __LINE__); return {}; }
            if (exporter.outcome() != expected) { QTest::qFail(qPrintable(QStringLiteral("outcome %1").arg(int(exporter.outcome()))), __FILE__, __LINE__); return {}; }
            return path;
        };
        ClipExportOptions keep; keep.keepQuality = true;
        // Copied: the pictures of both parts are those of the original, the removed ones are gone, and no folder of parts is left.
        const auto source = packetSums(m_source, "v:0"); const int keyFrame = int(qRound(key / 1000.0 * m_info.fps));
        const auto copied = run(edit, "lab-cut-copy.mp4", keep, ClipExporter::Outcome::Copied); QVERIFY(!copied.isEmpty());
        const auto copiedVideo = packetSums(copied, "v:0"); QVERIFY(copiedVideo.size() > 10);
        const int firstPart = int(copiedVideo.indexOf(source[keyFrame])); QVERIFY2(firstPart >= 14 && firstPart <= 16, qPrintable(QString::number(firstPart)));
        QCOMPARE(copiedVideo.mid(0, firstPart), source.mid(0, firstPart)); QCOMPARE(copiedVideo.mid(firstPart), source.mid(keyFrame, copiedVideo.size() - firstPart));
        { ClipReader reader(copied, false); QVERIFY2(std::abs(reader.info().durationMs - keptDuration(edit)) < 120, qPrintable(QString::number(reader.info().durationMs))); QCOMPARE(reader.info().audio.size(), 3); }
        QVERIFY(QDir(m_directory.path()).entryList({".clipsapp-parts-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
        // To the frame: encoded in one go, the parts end to end, each track with them.
        ClipExportOptions exact = keep; exact.exactStart = true;
        const auto encoded = run(loose, "lab-cut-exact.mp4", exact, ClipExporter::Outcome::Encoded); QVERIFY(!encoded.isEmpty());
        { ClipReader reader(encoded, false); QVERIFY2(std::abs(reader.info().durationMs - keptDuration(loose)) < 120, qPrintable(QString::number(reader.info().durationMs))); QCOMPARE(reader.info().audio.size(), 3); QCOMPARE(reader.info().size, m_info.size); }
        // The same edit as a GIF, or as its sound alone: neither is a clip, and each has its own kind of file.
        ClipExportOptions gif; gif.kind = ClipExportOptions::Kind::Gif;
        const auto animated = run(edit, "lab.gif", gif, ClipExporter::Outcome::Encoded); QVERIFY(!animated.isEmpty());
        { QFile file(animated); QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.read(6), QByteArray("GIF89a")); QVERIFY(file.size() > 1000); }
        ClipExportOptions sound; sound.kind = ClipExportOptions::Kind::Sound;
        const auto heard = run(edit, "lab.m4a", sound, ClipExporter::Outcome::Encoded); QVERIFY(!heard.isEmpty()); QVERIFY(packetSums(heard, "a:0").size() > 20); QVERIFY(packetSums(heard, "v:0").isEmpty());
        { ClipExporter exporter; QString error; QVERIFY(!exporter.start(m_info, edit, m_directory.filePath("lab-wrong.mp4"), error, {"libopenh264"}, gif)); QVERIFY2(error.contains("GIF"), qPrintable(error));
          auto silent = edit; for (auto& track : silent.tracks) track.muted = true; QVERIFY(!exporter.start(m_info, silent, m_directory.filePath("lab-silent.m4a"), error, {"libopenh264"}, sound)); QVERIFY2(error.contains(QStringLiteral("audible")), qPrintable(error)); }
        QCOMPARE(digest(m_source), m_digest);

        // Played, the clip goes from the start of a removed passage to its end; paused, it can be shown inside it.
        {
            ClipPlayer player(nullptr, false); player.load(m_source); QTRY_VERIFY_WITH_TIMEOUT(player.snapshot().loaded, 5000);
            auto skipping = defaultEdit(m_info); skipping.cuts = {{500, key}}; player.setEdit(skipping); player.seek(700); QTRY_COMPARE_WITH_TIMEOUT(player.snapshot().positionMs, qint64(700), 3000);
            player.seek(400); QTRY_COMPARE_WITH_TIMEOUT(player.snapshot().positionMs, qint64(400), 3000); player.setPlaying(true);
            bool inside = false; QElapsedTimer watch; watch.start();
            while (watch.elapsed() < 4000) { const auto at = player.snapshot().positionMs; inside |= at > 560 && at < key - 40; if (at >= key + 100) break; QTest::qWait(3); }
            QVERIFY2(!inside, "the removed passage was played"); QVERIFY(player.snapshot().positionMs >= key + 100);
            player.close();
        }
        // The timeline: a removed passage is given back by its arrow, its ends are dragged, and the start stops short of it; a bookmark clicked brings the clip there.
        {
            ClipTimeline timeline; timeline.setAttribute(Qt::WA_DontShowOnScreen); timeline.resize(816, 250); auto shown = defaultEdit(m_info); shown.cuts = {{length / 5, length * 3 / 5}}; timeline.setClip(m_info, shown); timeline.show();
            QSignalSpy cuts(&timeline, &ClipTimeline::cutsChanged), trimmed(&timeline, &ClipTimeline::trimChanged), sought(&timeline, &ClipTimeline::seekRequested);
            // The lane goes from x = 220 to x = 803: the passage from 336.6 to 569.8, its arrow in the middle.
            QTest::mousePress(&timeline, Qt::LeftButton, Qt::NoModifier, {566, 50}); QTest::mouseMove(&timeline, {600, 50}); QTest::mouseRelease(&timeline, Qt::LeftButton, Qt::NoModifier, {600, 50});
            QVERIFY(!cuts.isEmpty()); auto moved = cuts.last().first().value<QList<ClipCut>>(); QCOMPARE(moved.size(), 1); QCOMPARE(moved[0].fromMs, length / 5);
            QVERIFY2(std::abs(moved[0].toMs - (length * 3 / 5 + qRound64(34 / 583.0 * length))) < 25, qPrintable(QString::number(moved[0].toMs))); QCOMPARE(sought.last().first().toLongLong(), moved[0].toMs);
            QTest::mousePress(&timeline, Qt::LeftButton, Qt::NoModifier, {214, 50}); QTest::mouseMove(&timeline, {500, 50}); QTest::mouseRelease(&timeline, Qt::LeftButton, Qt::NoModifier, {500, 50});
            QVERIFY(!trimmed.isEmpty()); QCOMPARE(trimmed.last()[0].toLongLong(), length / 5 - 50);
            timeline.setMarks({length / 2}); QTest::mouseClick(&timeline, Qt::LeftButton, Qt::NoModifier, {514, 8}); QCOMPARE(sought.last().first().toLongLong(), length / 2);
            const double middle = (220 + 583.0 * (length / 5) / length + 220 + 583.0 * moved[0].toMs / length) / 2;
            QTest::mouseClick(&timeline, Qt::LeftButton, Qt::NoModifier, {qRound(middle), 50}); QVERIFY(cuts.last().first().value<QList<ClipCut>>().isEmpty());
        }
        // The editor: a passage is removed from the image shown, undone and redone; a shape is a step like another; a bookmark is set and removed.
        const auto drafts = m_directory.filePath("lab-drafts.json");
        {
            ClipEditor editor; editor.setAttribute(Qt::WA_DontShowOnScreen); editor.resize(1250, 800); editor.setDraftsFile(drafts); editor.show(); editor.setMarks({1500}); editor.openClip(m_source);
            auto* start = editor.findChild<QDoubleSpinBox*>("trim-start"); QTRY_VERIFY_WITH_TIMEOUT(start->isEnabled(), 5000);
            auto* remove = editor.findChild<QPushButton*>("cut-here"); auto* undo = editor.findChild<QPushButton*>("editor-undo"); auto* redo = editor.findChild<QPushButton*>("editor-redo"); auto* summary = editor.findChild<QLabel*>("cuts-summary");
            auto* shape = editor.findChild<QPushButton*>("crop-ratio-2"); auto* mark = editor.findChild<QPushButton*>("mark-here");
            QVERIFY(remove && undo && redo && summary && shape && mark); QVERIFY(!editor.findChild<QWidget*>("crop-vertical-mode")); QVERIFY(!editor.findChild<QWidget*>("export-fade")); QVERIFY(remove->isVisible()); QVERIFY(undo->isVisible()); QVERIFY(!undo->isEnabled());
            { auto* format = editor.findChild<Segmented*>("export-format"); auto* button = editor.findChild<QPushButton*>("export-clip"); auto* weight = editor.findChild<Segmented*>("export-weight"); QVERIFY(format && format->isVisible());
              QVERIFY(!button->isEnabled()); format->setCurrentIndex(1); QCOMPARE(button->text(), QStringLiteral("Exporter le GIF")); QVERIFY(button->isEnabled()); QVERIFY(!weight->isVisible()); QVERIFY(editor.findChild<QLabel*>("export-format-summary")->isVisible());
              format->setCurrentIndex(2); QCOMPARE(button->text(), QStringLiteral("Exporter le son")); QVERIFY(button->isEnabled());
              format->setCurrentIndex(0); QCOMPARE(button->text(), QStringLiteral("Exporter le clip")); QVERIFY(!button->isEnabled()); QVERIFY(weight->isVisible()); } QVERIFY(!editor.touched());
            editor.showPosition(600); QTRY_COMPARE_WITH_TIMEOUT(editor.position(), qint64(600), 3000); remove->click();
            QCOMPARE(editor.currentEdit().cuts.size(), 1); QCOMPARE(editor.currentEdit().cuts[0].fromMs, qint64(600)); QVERIFY(editor.currentEdit().cuts[0].toMs >= 650); QVERIFY(summary->isVisible()); QCOMPARE(summary->text(), QStringLiteral("1 passage retiré"));
            // The passage ends where it was set, to the frame: no key picture pulls its end any more.
            QCOMPARE(editor.currentEdit().cuts[0].toMs, qint64(1100)); QVERIFY(editor.touched()); QVERIFY(undo->isEnabled());
            const auto withCut = editor.currentEdit(); editor.undo(); QVERIFY(editor.currentEdit().cuts.isEmpty()); QVERIFY(summary->isHidden()); QVERIFY(redo->isEnabled()); QVERIFY(!editor.touched());
            editor.redo(); QCOMPARE(editor.currentEdit().cuts, withCut.cuts); QVERIFY(!redo->isEnabled());
            // A shape is a step like another: 9:16 cuts the sides off, and is undone and redone.
            QTest::qWait(750); shape->click(); QCOMPARE(editor.currentEdit().crop.size(), QSize(108, 192)); QVERIFY(shape->isChecked()); QVERIFY(editor.findChild<QLabel*>("export-cut-summary")->isHidden());
            editor.undo(); QCOMPARE(editor.currentEdit().crop, QRect(QPoint(), m_info.size)); QVERIFY(!shape->isChecked()); editor.redo(); QCOMPARE(editor.currentEdit().crop.size(), QSize(108, 192)); QVERIFY(shape->isChecked());
            QSignalSpy marks(&editor, &ClipEditor::marksChanged); mark->click(); QCOMPARE(marks.size(), 1); QCOMPARE(marks.last()[1].value<QList<qint64>>(), (QList<qint64>{600, 1500}));
            mark->click(); QCOMPARE(marks.last()[1].value<QList<qint64>>(), QList<qint64>{1500});
            QTest::qWait(400); QVERIFY(editor.grab().save(previewPath("lab-editor.png")));
            // At the least width of the window, the editor still fits.
            editor.resize(1190, 650); QTest::qWait(100); editor.resize(980, 650); QTest::qWait(200); QCOMPARE(editor.width(), 980); { auto* side = editor.findChild<QWidget*>("inspector"); QVERIFY2(side->width() <= side->parentWidget()->width(), qPrintable(QStringLiteral("%1 / %2").arg(side->width()).arg(side->parentWidget()->width()))); }
            QVERIFY(editor.grab().save(previewPath("lab-editor-compact.png"))); editor.resize(1250, 800); QTest::qWait(50);
            editor.suspend(); QVERIFY(QFile::exists(drafts));
        }
        // The next launch opens the clip on the edit that was left.
        {
            ClipEditor editor; editor.setAttribute(Qt::WA_DontShowOnScreen); editor.resize(1250, 800); editor.setDraftsFile(drafts); editor.show(); editor.openClip(m_source);
            auto* start = editor.findChild<QDoubleSpinBox*>("trim-start"); QTRY_VERIFY_WITH_TIMEOUT(start->isEnabled(), 5000);
            QCOMPARE(editor.currentEdit().cuts.size(), 1); QCOMPARE(editor.currentEdit().cuts[0].fromMs, qint64(600)); QCOMPARE(editor.currentEdit().crop.size(), QSize(108, 192)); QVERIFY(editor.touched());
            QVERIFY(editor.findChild<QPushButton*>("crop-ratio-2")->isChecked());
            // It is exported as a GIF without becoming a clip of the library, and the edit stays to be exported.
            auto* exporter = editor.findChild<ClipExporter*>(); QSignalSpy done(exporter, &ClipExporter::completed), failed(exporter, &ClipExporter::failed), asClip(&editor, &ClipEditor::exported); QString error;
            const auto path = m_directory.filePath("lab-editor.gif"); QVERIFY2(editor.exportOtherTo(ClipExportOptions::Kind::Gif, path, error), qPrintable(error));
            QTRY_VERIFY_WITH_TIMEOUT(!done.isEmpty() || !failed.isEmpty(), 60000); QVERIFY2(failed.isEmpty(), failed.isEmpty() ? "" : qPrintable(failed.first().first().toString()));
            QVERIFY(QFile::exists(path)); QVERIFY(asClip.isEmpty()); QVERIFY(editor.touched());
            auto* reveal = editor.findChild<QPushButton*>("export-reveal"); QVERIFY(reveal); QSignalSpy revealed(&editor, &ClipEditor::revealRequested); reveal->click(); QCOMPARE(revealed.size(), 1); QCOMPARE(revealed.first().first().toString(), path);
            // Reset, the clip is as it opens; the reset is a step like another.
            editor.findChild<QPushButton*>("editor-reset")->click(); QVERIFY(editor.currentEdit().cuts.isEmpty()); QVERIFY(!editor.touched()); editor.undo(); QCOMPARE(editor.currentEdit().cuts.size(), 1);
            editor.suspend();
        }
        QCOMPARE(digest(m_source), m_digest);
    }
    void timelineZoomAndPanKeepCoordinatesPreciseWithoutChangingTheClip() {
        ClipTimeline timeline; timeline.setAttribute(Qt::WA_DontShowOnScreen); timeline.resize(816, 250); timeline.setClip(m_info, defaultEdit(m_info)); timeline.show(); QSignalSpy sought(&timeline, &ClipTimeline::seekRequested);
        const auto span = qRound64(m_info.durationMs / 4.0);
        timeline.setZoom(4, 1500); QCOMPARE(timeline.visibleDuration(), span); QCOMPARE(timeline.viewStart(), qRound64(1500 - span / 2.0));
        QTest::mouseClick(&timeline, Qt::LeftButton, Qt::NoModifier, {511, 105}); QVERIFY(qAbs(sought.last().first().toLongLong() - 1500) <= 1);
        timeline.setViewStart(90000); QCOMPARE(timeline.viewStart(), m_info.durationMs - timeline.visibleDuration()); timeline.setZoom(128, 1500); QCOMPARE(timeline.grab().width(), 816); timeline.setZoom(1); QCOMPARE(timeline.viewStart(), qint64(0));
        ClipEditor editor; editor.setAttribute(Qt::WA_DontShowOnScreen); editor.show(); editor.openClip(m_source); auto* zoom = editor.findChild<QSlider*>("timeline-zoom"); QTRY_VERIFY_WITH_TIMEOUT(zoom->isEnabled(), 5000); zoom->setValue(4); QCOMPARE(editor.findChild<ClipTimeline*>()->zoomFactor(), 16.0); QVERIFY(!editor.findChild<QPushButton*>("export-clip")->isEnabled()); editor.suspend();
    }
    void nativeFileDragOffersOnlyVisibleAvailableFilesWithoutModelDataOrSourceChanges() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto first = directory.filePath(QStringLiteral("Clip été #1.mp4"));
        const auto hidden = directory.filePath("hidden.mp4");
        const auto last = directory.filePath(QStringLiteral("Deuxième clip + son.mp4"));
        for (const auto& path : {first, hidden, last}) QVERIFY(QFile::copy(m_source, path));
        ClipListView list;
        const QStringList paths{first, first, hidden, directory.filePath("missing.mp4"), directory.path(), last};
        auto* header = new QStandardItem; header->setFlags(Qt::NoItemFlags); header->setData(true, ClipRole::Header); header->setData(first, ClipRole::Path); list.clips()->appendRow(header);
        for (const auto& path : paths) {
            auto* row = new QStandardItem(QStringLiteral("The displayed name is not a file path")); row->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
            row->setData("not-a-path|123|456", ClipRole::Key); row->setData(path, ClipRole::Path); list.clips()->appendRow(row);
        }
        // A date heading can never be selected or dragged; a hidden row is not part of the drag either.
        list.selectAll(); list.setRowHidden(3, true); QCOMPARE(list.selectedPaths(), (QStringList{first, first, directory.filePath("missing.mp4"), directory.path(), last}));
        std::unique_ptr<QMimeData> payload(list.dragPayload()); QVERIFY(payload);
        QCOMPARE(payload->urls(), (QList<QUrl>{QUrl::fromLocalFile(first), QUrl::fromLocalFile(last)}));
        QCOMPARE(payload->formats(), QStringList{"text/uri-list"}); QVERIFY(payload->data("text/uri-list").size() < 4096);
        QVERIFY(!payload->hasFormat("application/x-qabstractitemmodeldatalist")); QVERIFY(!payload->hasFormat("video/mp4"));
        std::unique_ptr<QMimeData> fromModel(list.model()->mimeData(list.selectionModel()->selectedIndexes())); QVERIFY(fromModel); QCOMPARE(fromModel->formats(), QStringList{"text/uri-list"});
        QCOMPARE(list.model()->supportedDragActions(), Qt::DropActions(Qt::CopyAction)); QCOMPARE(list.defaultDropAction(), Qt::CopyAction); QVERIFY(!list.acceptDrops());
        list.selectPaths({directory.filePath("missing.mp4")}); std::unique_ptr<QMimeData> missing(list.dragPayload()); QVERIFY(!missing);
        for (const auto& path : {first, hidden, last}) QCOMPARE(digest(path), m_digest);
        QCOMPARE(list.clips()->rowCount(), int(paths.size()) + 1);
    }
    void compressorDiscordCopyOfAnEditIsTemporaryAndTheEditIsKeptInHighQuality() {
        QTemporaryDir directory; const auto original = directory.filePath("source.mp4"); QVERIFY(QFile::copy(m_source, original));
        ConfigStore store(directory.filePath("config")); auto config = AppConfig::defaults(); config.libraryPath = directory.path(); config.clipSavedSound = false; config.clipSavedNotification = false; QString error; QVERIFY(store.save(config, error));
        MainWindow window(directory.filePath("config")); window.setAttribute(Qt::WA_DontShowOnScreen); window.show(); auto* library = window.findChild<ClipListView*>("clip-library"); QTRY_COMPARE_WITH_TIMEOUT(clipPaths(library), QStringList{original}, 3000); emit library->openRequested(original);
        auto* editor = window.findChild<ClipEditor*>(); auto* width = editor->findChild<QSpinBox*>("crop-width"); QTRY_VERIFY_WITH_TIMEOUT(width->isEnabled(), 5000); width->setValue(160); editor->findChild<QDoubleSpinBox*>("trim-start")->setValue(0.4); editor->findChild<QDoubleSpinBox*>("trim-end")->setValue(2.4); editor->findChild<QSlider*>("track-volume-0")->setValue(50); editor->findChild<QAbstractButton*>("track-mute-2")->setChecked(true);
        // The compressor first asks what for; Discord is one of its two answers.
        editor->findChild<QPushButton*>("compress-editor")->click(); auto* dialog = window.findChild<CompressorDialog*>(); auto* batch = window.findChild<DiscordBatch*>(); QVERIFY(dialog); QVERIFY(batch);
        auto* start = dialog->findChild<QPushButton*>("compressor-start"); QVERIFY(!start->isEnabled()); QVERIFY(dialog->grab().save(previewPath("compressor-goal.png")));
        dialog->findChild<QPushButton*>("compressor-goal-discord")->click(); QVERIFY(start->isEnabled());
        QSignalSpy ready(batch, &DiscordBatch::shareReady), hq(batch, &DiscordBatch::highQualityReady); dialog->findChild<QDoubleSpinBox*>("discord-limit-mb")->setValue(1);
        QVERIFY(dialog->grab().save(previewPath("compressor-discord-options.png"))); start->click();
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 15000); QCOMPARE(hq.size(), 1); QTRY_VERIFY_WITH_TIMEOUT(!batch->running(), 3000); const auto share = ready.first().first().toString(); const auto quality = hq.first().first().toString();
        QVERIFY(QFileInfo(share).size() <= 1000000); QCOMPARE(digest(original), m_digest);
        for (const auto& path : {share, quality}) { ClipReader reader(path, false); QCOMPARE(reader.info().size.width(), 160); QVERIFY(qAbs(reader.info().durationMs - 2000) <= 60); QCOMPARE(reader.info().audio.size(), 1); const auto audio = samples(reader, defaultEdit(reader.info()).tracks); QVERIFY(qAbs(amplitude(audio, 330) - 0.06) < 0.018); QVERIFY(amplitude(audio, 550) < 0.005); }
        // The copy lives outside the library, where nothing piles up; the edit in high quality joins the library.
        QVERIFY(!QDir::cleanPath(share).startsWith(QDir::cleanPath(directory.path()), Qt::CaseInsensitive)); QVERIFY(QDir::cleanPath(share).startsWith(QDir::cleanPath(QDir::tempPath()), Qt::CaseInsensitive));
        QTRY_COMPARE_WITH_TIMEOUT(clipPaths(library).size(), 2, 3000); QVERIFY(!QDir(directory.filePath("Partage Discord")).exists());
        // The library keeps saying whether each clip fits the limit chosen.
        QTRY_COMPARE_WITH_TIMEOUT(library->clips()->index(library->rowOf(original), 0).data(ClipRole::FitText).toString(), QFileInfo(original).size() > 1000000 ? QStringLiteral("Plus de 1 Mo") : QStringLiteral("Prêt pour Discord"), 3000);
        library->selectAll(); std::unique_ptr<QMimeData> originals(library->dragPayload()); QVERIFY(originals);
        QCOMPARE(originals->urls().size(), 2); QVERIFY(originals->urls().contains(QUrl::fromLocalFile(original))); QVERIFY(originals->urls().contains(QUrl::fromLocalFile(quality)));
        QVERIFY(dialog->findChild<QPushButton*>("compressor-close")->isVisible()); QTest::qWait(30); QVERIFY(dialog->grab().save(previewPath("compressor-discord-ready.png")));
        // Closed, the dialog takes its copy with it.
        dialog->findChild<QPushButton*>("compressor-close")->click(); QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(share), 5000); QCOMPARE(digest(original), m_digest);
        window.setPage(MainWindow::Compressor); QTest::qWait(50); QVERIFY(window.grab().save(previewPath("compressor-page.png"))); window.close();
    }
    void compressorSavesRoomSummarizesThenReplacesTheOriginalAsItWas() {
        QTemporaryDir directory; const auto library = directory.filePath("clips"); QVERIFY(QDir().mkpath(library + "/Jeu"));
        // Heavy, as a recording is: the same picture and the same three tracks, at a quality that weighs.
        const auto clip = QDir(library).filePath("Jeu/Partie.mp4"), other = QDir(library).filePath("Jeu/Autre partie.mp4"); QProcess heavy;
        heavy.start(QDir(QCoreApplication::applicationDirPath()).filePath("ffmpeg.exe"), {"-nostdin", "-v", "error", "-i", m_source, "-map", "0", "-vf", "scale=960:576", "-c:v", "mpeg4", "-q:v", "1", "-c:a", "copy", clip});
        QVERIFY(heavy.waitForFinished(30000)); QVERIFY2(heavy.exitCode() == 0, heavy.readAllStandardError().constData()); QVERIFY(QFile::copy(clip, other)); const auto original = digest(clip);
        // An old date, as the clips of a library have: the compressed file keeps it, and its place in the list with it.
        const QDateTime long_ago(QDate(2026, 3, 14), QTime(21, 5)); for (const auto& path : {clip, other}) { QFile file(path); QVERIFY(file.open(QIODevice::ReadWrite)); QVERIFY(file.setFileTime(long_ago, QFileDevice::FileModificationTime)); }
        const auto trash = directory.filePath("trash"); QVERIFY(QDir().mkpath(trash));
        const ClipTrashOperation toTrash = [&](const QString& path, QString&) { return QFile::rename(path, QDir(trash).filePath(QFileInfo(path).fileName())); };
        CompressBatch batch(nullptr, toTrash); QSignalSpy replaced(&batch, &CompressBatch::replaced), finished(&batch, &CompressBatch::finished);
        // The processor's AV1: the same result on any machine, with or without a graphics card.
        CompressOptions options; options.settings.processor = true; options.review = true;
        batch.start({clip}, options); QTRY_VERIFY_WITH_TIMEOUT(!batch.running(), 60000); QCOMPARE(batch.jobs().size(), 1);
        const auto job = batch.jobs().first(); QVERIFY2(job.state == CompressJob::Review, qPrintable(job.error + job.note)); QVERIFY(QFileInfo::exists(job.output)); QVERIFY(job.after < job.before);
        QCOMPARE(digest(clip), original);
        { ClipReader reader(job.output, false); const auto info = reader.info(); QCOMPARE(info.audio.size(), 3); QCOMPARE(info.audio[0].name, QString("Micro")); QCOMPARE(info.size, QSize(960, 576)); QVERIFY(qAbs(info.durationMs - m_info.durationMs) <= 100); QVERIFY(info.compressed); QCOMPARE(info.videoCodec, QString("av1")); QCOMPARE(videoCodecOf(job.output), QString("av1")); QCOMPARE(videoCodecOf(m_source), QString("h264"));
          const auto audio = samples(reader, defaultEdit(info).tracks); QVERIFY(qAbs(amplitude(audio, 330) - 0.12) < 0.015); QVERIFY(qAbs(amplitude(audio, 550) - 0.12) < 0.015); }
        // Replaced: same place, same name, same date; the original waits in the trash.
        batch.replace(0, false); QTRY_COMPARE_WITH_TIMEOUT(replaced.size(), 1, 10000); QCOMPARE(batch.jobs().first().state, CompressJob::Replaced);
        QCOMPARE(replaced.first()[0].toString(), clip); QCOMPARE(replaced.first()[1].toString(), clip); QVERIFY(!QFileInfo::exists(job.output));
        QCOMPARE(QFileInfo(clip).lastModified(), long_ago); QVERIFY(QFileInfo(clip).size() < QFileInfo(other).size()); QCOMPARE(digest(QDir(trash).filePath("Partie.mp4")), original);
        // Compressed once, it is not compressed again.
        batch.start({clip}, options); QTRY_VERIFY_WITH_TIMEOUT(!batch.running(), 10000); QCOMPARE(batch.jobs().first().state, CompressJob::Skipped);
        // Chosen one by one, after a warning, it is compressed all the same.
        options.again = true; batch.start({clip}, options); QTRY_VERIFY_WITH_TIMEOUT(!batch.running(), 60000);
        QVERIFY(batch.jobs().first().state == CompressJob::Review || batch.jobs().first().state == CompressJob::Kept); batch.discard(0); options.again = false;
        { DiscordBatch discord; ThumbnailCache cache; CompressorDialog::Setup setup; setup.paths = {clip, other}; setup.goal = CompressorDialog::Space;
          CompressorDialog dialog(&discord, &batch, &cache, setup, ShareOptions{}, CompressSettings{}, nullptr); dialog.setAttribute(Qt::WA_DontShowOnScreen); dialog.show();
          auto* warning = dialog.findChild<QWidget*>("compress-again-warning"); QVERIFY(warning); QTRY_VERIFY_WITH_TIMEOUT(warning->isVisible(), 5000);
          QVERIFY(dialog.findChild<QWidget*>("compress-again-0")->isVisible()); QVERIFY(!dialog.findChild<QWidget*>("compress-again-1")->isVisible()); QVERIFY(dialog.findChild<QPushButton*>("compressor-start")->isEnabled());
          // In a batch they are left out unless asked for: the counts say what will really be compressed.
          auto* again = dialog.findChild<QCheckBox*>("compress-again-toggle"); QVERIFY(again); QVERIFY(again->isVisible()); QVERIFY(!again->isChecked());
          QCOMPARE(dialog.findChild<QPushButton*>("compressor-start")->text(), QStringLiteral("Compresser le clip"));
          again->click(); QCOMPARE(dialog.findChild<QPushButton*>("compressor-start")->text(), QStringLiteral("Compresser 2 clips")); again->click();
          QVERIFY(dialog.grab().save(previewPath("compressor-again-warning.png"))); dialog.reject();
          // The page of the compressor no longer offers it among the heaviest.
          const auto entry = [](const QString& path) { const QFileInfo file(path); return ClipEntry{path, file.completeBaseName(), QStringLiteral("Jeu"), QStringLiteral("mp4"), file.size(), file.lastModified()}; };
          CompressorPage page(&cache, &batch); page.setAttribute(Qt::WA_DontShowOnScreen); page.resize(900, 700); page.show(); page.setClips({entry(clip), entry(other)}, 20000000);
          auto* note = page.findChild<QWidget*>("heaviest-compressed-note"); QTRY_VERIFY_WITH_TIMEOUT(note->isVisible(), 5000);
          QVERIFY(page.findChild<QCheckBox*>("heaviest-check-0")); QTRY_VERIFY_WITH_TIMEOUT(!page.findChild<QCheckBox*>("heaviest-check-1"), 3000); }
        // Several at once replace their originals as they go; deleted for good, they never reach the trash.
        options.review = false; options.permanent = true; const auto trashed = QDir(trash).entryList(QDir::Files).size(); finished.clear();
        batch.start({clip, other, QDir(library).filePath("absent.mp4")}, options); QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 60000);
        QCOMPARE(batch.jobs()[0].state, CompressJob::Skipped); QCOMPARE(batch.jobs()[1].state, CompressJob::Replaced); QCOMPARE(batch.jobs()[2].state, CompressJob::Failed);
        QCOMPARE(QDir(trash).entryList(QDir::Files).size(), trashed); QCOMPARE(QFileInfo(other).lastModified(), long_ago); QVERIFY(batch.savedBytes() > 0);
        { ClipReader reader(other, false); QVERIFY(reader.info().compressed); QCOMPARE(reader.info().audio.size(), 3); }
        QVERIFY(QDir(QDir(library).filePath("Jeu")).entryList({"*.part"}, QDir::Files | QDir::Hidden).isEmpty());
    }
    void compressorDialogOffersRoomForOneClipAndTheWholeLibrary() {
        QTemporaryDir directory; const auto library = directory.filePath("clips"); QVERIFY(QDir().mkpath(library));
        QStringList paths; for (const auto& name : {"Un", "Deux"}) { const auto path = QDir(library).filePath(QString::fromLatin1(name) + ".mp4"); QVERIFY(QFile::copy(m_source, path)); paths.append(path); }
        ConfigStore store(directory.filePath("config")); auto config = AppConfig::defaults(); config.libraryPath = library; QString error; QVERIFY(store.save(config, error));
        MainWindow window(directory.filePath("config")); window.setAttribute(Qt::WA_DontShowOnScreen); window.show(); auto* list = window.findChild<ClipListView*>("clip-library"); QTRY_COMPARE_WITH_TIMEOUT(clipPaths(list).size(), 2, 3000);
        // From the selection: the goal is asked, saving room shows its own settings.
        list->selectPaths({paths[0]}); auto* compress = window.findChild<QPushButton*>("compress-library-selection"); QVERIFY(compress); QVERIFY(compress->isEnabled()); compress->click();
        auto* dialog = window.findChild<CompressorDialog*>(); QVERIFY(dialog); dialog->findChild<QPushButton*>("compressor-goal-space")->click();
        QVERIFY(dialog->findChild<Segmented*>("compress-level")->isVisible()); QVERIFY(!dialog->findChild<QCheckBox*>("compress-permanent"));
        QCOMPARE(dialog->findChild<QPushButton*>("compressor-start")->text(), QStringLiteral("Compresser le clip")); QVERIFY(dialog->grab().save(previewPath("compressor-space-options.png")));
        dialog->reject(); QTRY_VERIFY_WITH_TIMEOUT(!window.findChild<CompressorDialog*>(), 3000);
        // The whole library, from the page of the compressor: room only, the trash or not.
        window.setPage(MainWindow::Compressor); window.findChild<QPushButton*>("compress-library")->click(); dialog = window.findChild<CompressorDialog*>(); QVERIFY(dialog);
        QVERIFY(!dialog->findChild<QPushButton*>("compressor-goal-discord")->isEnabled()); QVERIFY(dialog->findChild<QCheckBox*>("compress-permanent"));
        QCOMPARE(dialog->findChild<QPushButton*>("compressor-start")->text(), QStringLiteral("Compresser la bibliothèque")); QVERIFY(dialog->grab().save(previewPath("compressor-library-options.png")));
        dialog->reject(); QTRY_VERIFY_WITH_TIMEOUT(!window.findChild<CompressorDialog*>(), 3000);
        // The heaviest clips are ticked like those of the library, and compressed together.
        auto* selection = window.findChild<QWidget*>("heaviest-selection"); QVERIFY(selection); QVERIFY(selection->isHidden());
        window.findChild<QCheckBox*>("heaviest-check-0")->click(); window.findChild<QCheckBox*>("heaviest-check-1")->click(); QVERIFY(!selection->isHidden());
        QCOMPARE(window.findChild<QLabel*>("heaviest-selection-count")->text(), QStringLiteral("2 clips cochés")); QVERIFY(window.findChild<QCheckBox*>("heaviest-check-all")->isChecked());
        auto* mode=window.findChild<Segmented*>("compress-purpose");QVERIFY(mode);
        auto* action=window.findChild<QPushButton*>("compress-checked");QVERIFY(action && action->isEnabled());
        mode->setCurrentIndex(1);QVERIFY(window.findChild<QPushButton*>("compress-limit")->isVisible());
        QVERIFY(!window.findChild<QPushButton*>("compress-library")->isVisible());
        mode->setCurrentIndex(0);QVERIFY(window.findChild<QPushButton*>("compress-library")->isVisible());
        QTest::qWait(410); QVERIFY(window.grab().save(previewPath("compressor-page-checked.png")));
        window.findChild<QPushButton*>("heaviest-compress")->click(); dialog = window.findChild<CompressorDialog*>(); QVERIFY(dialog);
        QCOMPARE(dialog->findChild<QPushButton*>("compressor-start")->text(), QStringLiteral("Compresser 2 clips")); dialog->reject(); QTRY_VERIFY_WITH_TIMEOUT(!window.findChild<CompressorDialog*>(), 3000);
        // What a compression gave, clip by clip.
        CompressJob done; done.name = QStringLiteral("Un"); done.state = CompressJob::Replaced; done.before = 415000000; done.after = 91500000;
        CompressJob kept; kept.name = QStringLiteral("Deux"); kept.state = CompressJob::Kept; kept.before = 20000000; kept.note = QStringLiteral("Déjà compact : rien à gagner");
        QString heading; QTimer::singleShot(0, &window, [&] { auto* report = window.findChild<QDialog*>("compression-report"); if (!report) return; heading = report->findChild<QLabel*>()->text(); for (auto* text : report->findChildren<QLabel*>()) if (text->text().endsWith(QStringLiteral("gagnés"))) heading = text->text();
            report->grab().save(previewPath("compression-report.png")); report->findChild<QPushButton*>("report-close")->click(); });
        showCompressionReport(&window, {done, kept}, false); QCOMPARE(heading, QStringLiteral("324 Mo gagnés"));
        window.close();
    }
    void sharingBatchProcessesCompleteClipsContinuesAfterAnInvalidSourceAndCanBeRetried() {
        QTemporaryDir directory; const auto first = directory.filePath("first.mp4"), second = directory.filePath("second.mp4"), late = directory.filePath("late.mp4"); QVERIFY(QFile::copy(m_source, first)); QVERIFY(QFile::copy(m_source, second));
        DiscordBatch batch; QSignalSpy ready(&batch, &DiscordBatch::shareReady), hq(&batch, &DiscordBatch::highQualityReady), finished(&batch, &DiscordBatch::finished);
        ShareOptions options; options.directory = directory.filePath("Partage Discord"); batch.start({first, late, second}, options); QVERIFY(batch.running());
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 2, 10000); QTRY_VERIFY_WITH_TIMEOUT(!batch.running(), 3000); QVERIFY(hq.isEmpty()); QCOMPARE(digest(first), m_digest); QCOMPARE(digest(second), m_digest);
        for (const auto& row : ready) { ClipReader reader(row.first().toString(), false); QCOMPARE(reader.info().size, m_info.size); QVERIFY(qAbs(reader.info().durationMs - m_info.durationMs) <= 50); QCOMPARE(reader.info().audio.size(), 1); }
        QCOMPARE(batch.jobs().size(), 3); QCOMPARE(batch.jobs()[0].state, ShareJob::Ready); QCOMPARE(batch.jobs()[1].state, ShareJob::Failed); QCOMPARE(batch.jobs()[2].state, ShareJob::Ready);
        QVERIFY(!batch.jobs()[1].error.isEmpty()); QVERIFY(batch.jobs()[0].copied); QCOMPARE(batch.percent(), 100); QCOMPARE(finished.last()[0].toInt(), 2); QCOMPARE(finished.last()[1].toInt(), 1);
        // The failed clip waits for a retry; once the file is back, the retry succeeds on its own.
        QVERIFY(QFile::copy(m_source, late)); batch.retry(1); QVERIFY(batch.running());
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 3, 10000); QTRY_VERIFY_WITH_TIMEOUT(!batch.running(), 3000); QCOMPARE(batch.jobs()[1].state, ShareJob::Ready); QCOMPARE(ready.last()[1].toString(), late);
        batch.remove(1); QCOMPARE(batch.jobs().size(), 2);
    }
    // The window of the compressor is as tall as what it shows, whatever it showed before: the list of the clips keeps its height.
    void compressorDialogIsAsTallAsWhatItShows() {
        DiscordBatch discord; CompressBatch batch(nullptr, [](const QString&, QString&) { return true; }); ThumbnailCache cache; CompressorDialog::Setup setup; setup.paths = {m_source}; setup.goal = CompressorDialog::Choose; setup.capturing = true;
        CompressorDialog dialog(&discord, &batch, &cache, setup, ShareOptions{}, CompressSettings{}, nullptr); dialog.setAttribute(Qt::WA_DontShowOnScreen); dialog.show();
        const auto spare = [&] { QCoreApplication::processEvents(); return dialog.height() - dialog.layout()->totalHeightForWidth(dialog.width()); };
        auto* space = dialog.findChild<QPushButton*>("compressor-goal-space"); auto* share = dialog.findChild<QPushButton*>("compressor-goal-discord"); QVERIFY(space && share); QCOMPARE(spare(), 0);
        auto* clips = dialog.findChild<QWidget*>("compress-clips"); QVERIFY(clips);
        space->click(); QCOMPARE(spare(), 0); const int first = dialog.height(); QVERIFY(clips->isVisible()); const int well = clips->height(); QVERIFY2(well < 50, qPrintable(QString::number(well))); QVERIFY(dialog.grab().save(previewPath("compressor-space.png")));
        share->click(); QCOMPARE(spare(), 0); QVERIFY(dialog.height() > first); QVERIFY(dialog.grab().save(previewPath("compressor-discord.png")));
        space->click(); QCOMPARE(spare(), 0); QCOMPARE(dialog.height(), first); QCOMPARE(clips->height(), well); QVERIFY(dialog.grab().save(previewPath("compressor-space-again.png")));
        dialog.reject();
    }
    void sizeEstimatesAnnounceWhatTheExporterWillDo() {
        ClipExportOptions options; options.maxBytes = 2000000; const auto whole = defaultEdit(m_info); const auto bytes = QFileInfo(m_source).size();
        // Small enough: copied as it is, and announced at its own size.
        auto plan = planSizedExport(m_info, whole, bytes, options); QVERIFY(plan.copyVideo); QVERIFY(plan.feasible); QCOMPARE(plan.estimatedBytes, bytes); QCOMPARE(plan.outputSize, m_info.size);
        // Too big: encoded under the limit, at a size announced below it, possibly at a smaller resolution.
        options.maxBytes = 75000; plan = planSizedExport(m_info, whole, bytes, options); QVERIFY(!plan.copyVideo); QVERIFY(plan.feasible); QVERIFY(plan.estimatedBytes <= options.maxBytes); QVERIFY(plan.estimatedBytes > options.maxBytes * 0.9);
        QVERIFY(plan.outputSize.width() <= m_info.size.width()); QCOMPARE(plan.outputSize.width() % 2, 0);
        const auto path = exported(whole, "estimated.discord.mp4", options); QVERIFY(!path.isEmpty()); QVERIFY(QFileInfo(path).size() <= options.maxBytes);
        ClipReader reader(path, false); QVERIFY(reader.info().size.width() <= plan.outputSize.width()); QVERIFY(reader.info().size.height() <= plan.outputSize.height());
        // An edit can never be a plain copy, and a limit too low for the duration is said before anything starts.
        auto edit = whole; edit.endMs = 1500; options.maxBytes = 2000000; QVERIFY(!planSizedExport(m_info, edit, bytes, options).copyVideo);
        options.maxBytes = 20000; QVERIFY(!planSizedExport(m_info, whole, bytes, options).feasible);
    }
    void cropMouseCoordinatesAndRenderedPreviewMatchTheSource() {
        VideoCanvas canvas; canvas.setAttribute(Qt::WA_DontShowOnScreen); canvas.resize(416, 256); canvas.show();
        QImage image(320, 192, QImage::Format_ARGB32); image.fill(Qt::red);
        for (int y = 48; y < 144; ++y) for (int x = 80; x < 240; ++x) image.setPixelColor(x, y, Qt::green);
        canvas.setFrame(image, image.size()); canvas.setCrop(image.rect()); canvas.setCropTool(true);
        QSignalSpy selected(&canvas, &VideoCanvas::cropSelected);
        QTest::mousePress(&canvas, Qt::LeftButton, Qt::NoModifier, {108, 68});
        QTest::mouseMove(&canvas, {308, 188}); QTest::mouseRelease(&canvas, Qt::LeftButton, Qt::NoModifier, {308, 188});
        QCOMPARE(selected.size(), 1);
        const auto crop = boundedCrop(selected.first().first().toRect(), image.size()); QCOMPARE(crop, QRect(80, 48, 160, 96));
        canvas.setCrop(crop); canvas.setCropTool(false); canvas.setResultPreview(true);
        const auto preview = canvas.grab().toImage();
        QCOMPARE(preview.pixelColor(208, 128), QColor(Qt::green)); QCOMPARE(preview.pixelColor(58, 58), QColor(Qt::green));
        // An accidental click must not replace the current crop.
        canvas.setCropTool(true); QTest::mouseClick(&canvas, Qt::LeftButton, Qt::NoModifier, {208, 128}); QCOMPARE(selected.size(), 1);
    }
    void editorShowsVideoAndAppliesCropAndAudioControls() {
        ClipEditor editor; editor.setAttribute(Qt::WA_DontShowOnScreen); editor.resize(1050, 740); editor.show(); editor.openClip(m_source);
        auto* player = editor.findChild<ClipPlayer*>(); QVERIFY(player);
        auto* width = editor.findChild<QSpinBox*>("crop-width"); QVERIFY(width);
        QTRY_VERIFY_WITH_TIMEOUT(width->isEnabled() && width->value() == 320, 5000);
        width->setValue(160); editor.findChild<QSpinBox*>("crop-height")->setValue(96); editor.findChild<QSpinBox*>("crop-x")->setValue(80); editor.findChild<QSpinBox*>("crop-y")->setValue(48);
        editor.findChild<QSlider*>("track-volume-0")->setValue(50); editor.findChild<QAbstractButton*>("track-mute-2")->setChecked(true);
        auto* timeline = editor.findChild<ClipTimeline*>(); QVERIFY(timeline); QTRY_VERIFY_WITH_TIMEOUT(timeline->hasAnalysis(), 5000);
        QVERIFY(editor.findChild<QSlider*>("track-volume-0")->isVisible()); QVERIFY(editor.findChild<QAbstractButton*>("track-mute-2")->isVisible());
        QTest::qWait(50); QVERIFY(!player->snapshot().image.isNull()); QCOMPARE(width->value(), 160);
        // Muting keeps the track on the timeline and says so in the export summary.
        QCOMPARE(timeline->volumes().size(), 3); QVERIFY(editor.findChild<QLabel*>("export-audio-summary")->text().contains(QStringLiteral("est muet")));
        QVERIFY(editor.grab().save(previewPath("editor.png")));
        editor.suspend(); QVERIFY(player->snapshot().image.isNull());
    }
    void analysisProducesBoundedRealWaveformsAndThumbnails() {
        const auto analysis = analyzeClip(m_source, m_stop); QVERIFY2(analysis.error.isEmpty(), qPrintable(analysis.error)); QCOMPARE(analysis.peaks.size(), 3);
        for (const auto& peaks : analysis.peaks) { QVERIFY(peaks.size() <= 1400); QVERIFY(!peaks.isEmpty()); const float peak = *std::max_element(peaks.begin(), peaks.end()); QVERIFY(peak > 0.09f && peak < 0.16f); }
        QVERIFY(!analysis.thumbnails.isEmpty()); QVERIFY(analysis.thumbnails.size() <= 10);
        for (const auto& thumbnail : analysis.thumbnails) { QVERIFY(!thumbnail.isNull()); QVERIFY(thumbnail.width() <= 144 && thumbnail.height() <= 82); }
    }
    void timelineHandlesTrimAndWaveformClicksSeekWithinTheSelection() {
        ClipTimeline timeline; timeline.setAttribute(Qt::WA_DontShowOnScreen); timeline.resize(816, 250); timeline.setClip(m_info, defaultEdit(m_info)); timeline.show();
        QSignalSpy trimmed(&timeline, &ClipTimeline::trimChanged), sought(&timeline, &ClipTimeline::seekRequested);
        // 816 px wide: the lane starts at x = 220, after the 208 px header and the 12 px left handle, and ends at x = 803.
        QTest::mousePress(&timeline, Qt::LeftButton, Qt::NoModifier, {220, 50}); QTest::mouseMove(&timeline, {317, 50}); QTest::mouseRelease(&timeline, Qt::LeftButton, Qt::NoModifier, {317, 50});
        QVERIFY(!trimmed.isEmpty()); QVERIFY(qAbs(trimmed.last()[0].toLongLong() - 500) < 15); QCOMPARE(trimmed.last()[1].toLongLong(), m_info.durationMs);
        QTest::mousePress(&timeline, Qt::LeftButton, Qt::NoModifier, {803, 50}); QTest::mouseMove(&timeline, {660, 50}); QTest::mouseRelease(&timeline, Qt::LeftButton, Qt::NoModifier, {660, 50});
        QVERIFY(qAbs(trimmed.last()[1].toLongLong() - 2264) < 20);
        // Grabbing the body of a handle, 8 px away from the cut, must not move the cut by itself.
        const auto end = trimmed.last()[1].toLongLong(); QTest::mouseClick(&timeline, Qt::LeftButton, Qt::NoModifier, {668, 50}); QCOMPARE(trimmed.last()[1].toLongLong(), end);
        QTest::mouseClick(&timeline, Qt::LeftButton, Qt::NoModifier, {463, 106}); QVERIFY(!sought.isEmpty()); QVERIFY(qAbs(sought.last()[0].toLongLong() - 1250) < 20);
        QTest::mouseClick(&timeline, Qt::LeftButton, Qt::NoModifier, {797, 140}); QCOMPARE(sought.last()[0].toLongLong(), trimmed.last()[1].toLongLong() - 1);
    }
    void sourceDialogSavesAutomaticModeAndAdditionalExclusions() {
        auto profile = AppConfig::defaults().profiles.first(); SourceCatalog catalog; catalog.applications = {{"C:/Discord.exe", "Discord"}, {"C:/Music.exe", "Musique"}};
        SourceDialog dialog(catalog, profile, &profile.sources[1], nullptr);
        auto* list = dialog.findChild<QListWidget*>("application-exclusions"); QVERIFY(list); QCOMPARE(list->count(), 2); list->item(1)->setCheckState(Qt::Checked);
        const auto source = dialog.source(); QCOMPARE(source.kind, SourceKind::ApplicationMix); QCOMPARE(source.targetId, QString("@applications")); QCOMPARE(source.excludedApplications, QStringList({"C:/Music.exe"})); QVERIFY(source.excludeSeparateApplications);
    }
    void libraryOpensTheFullEditorAndBackReleasesItsPlayer() {
        const auto configPath = m_directory.filePath("isolated-app-config"); ConfigStore store(configPath); auto config = AppConfig::defaults(); config.libraryPath = m_directory.path(); QString error; QVERIFY2(store.save(config, error), qPrintable(error));
        MainWindow window(configPath); window.setAttribute(Qt::WA_DontShowOnScreen); window.show();
        auto* list = window.findChild<ClipListView*>("clip-library"); QVERIFY(list); QTRY_VERIFY_WITH_TIMEOUT(clipPaths(list).contains(m_source), 3000);
        // Clips are grouped by day, newest first: the date has its own non-selectable row.
        QVERIFY(list->clips()->index(0, 0).data(ClipRole::Header).toBool());
        QVERIFY(!(list->clips()->index(0,0).flags() & Qt::ItemIsSelectable));
        QCOMPARE(list->clips()->index(0, 0).data(ClipRole::Name).toString(), QStringLiteral("Aujourd’hui"));
        const auto index = list->clips()->index(list->rowOf(m_source), 0); list->scrollTo(index); list->viewport()->grab();
        auto* cache = window.findChild<ThumbnailCache*>(); QVERIFY(cache);
        const auto key = index.data(ClipRole::Key).toString();
        QTRY_VERIFY_WITH_TIMEOUT(cache->preview(key) && !cache->preview(key)->image.isNull(), 5000);
        QCOMPARE(cache->preview(key)->info.size, m_info.size); QVERIFY(cache->preview(key)->image.width() <= 320); QCOMPARE(cache->meta(key)->tracks, 3);
        list->selectPaths({m_source}); QVERIFY(window.findChild<QWidget*>("library-selection-bar")->isHidden());QTRY_VERIFY(window.findChild<ReviewPane*>("clip-review")->isVisible()); QVERIFY(window.grab().save(previewPath("library-clips.png"))); list->clearSelection();
        emit list->openRequested(m_source);
        auto* timeline = window.findChild<ClipTimeline*>(); QVERIFY(timeline); QTRY_VERIFY_WITH_TIMEOUT(timeline->hasAnalysis(), 5000);
        // Keep navigation on wide displays, free the space in compact mode.
        QCOMPARE(window.findChild<QWidget*>("sidebar")->isVisible(),window.width()>=1360); QVERIFY(window.findChild<QWidget*>("strip")->isVisible()); QVERIFY(window.findChild<QSlider*>("track-volume-0")->isVisible()); QVERIFY(window.findChild<QAbstractButton*>("track-mute-2")->isVisible());
        QVERIFY(window.grab().save(previewPath("editor-app.png")));
        auto* player = window.findChild<ClipPlayer*>(); QVERIFY(player); QVERIFY(!player->snapshot().image.isNull());
        // At the minimum window size nothing is pushed out of the window: the inspector keeps its full width.
        window.resize(980, 650); QTest::qWait(100); auto* inspector = window.findChild<QWidget*>("inspector"); QVERIFY(inspector); QVERIFY(inspector->width() <= 310); QVERIFY(inspector->minimumSizeHint().width() <= inspector->width());
        QVERIFY(window.findChild<QWidget*>("sidebar")->isHidden()); QVERIFY(window.findChild<ClipEditor*>()->width() <= 980); QVERIFY(window.grab().save(previewPath("editor-compact.png")));
        window.findChild<QPushButton*>("editor-back")->click();
        QVERIFY(player->snapshot().image.isNull()); QVERIFY(!window.findChild<QWidget*>("sidebar")->isHidden());
        QTest::qWait(100); QVERIFY(window.grab().save(previewPath("library-compact.png"))); window.close();
    }
    // The side bar is four pages, the games are filters of the page, the strip is two tiles with their
    // switches, and the library shows as large thumbnails or as a list, with the same bar for what is selected.
    void studioQuickExport() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto original=directory.filePath("match.mp4"); QVERIFY(QFile::copy(m_source,original));
        const auto configPath=directory.filePath("config"); ConfigStore store(configPath);
        auto config=AppConfig::defaults(); config.libraryPath=directory.path(); config.clipSavedSound=false;
        config.clipSavedNotification=false; QString error; QVERIFY2(store.save(config,error),qPrintable(error));
        MainWindow win(configPath); win.setAttribute(Qt::WA_DontShowOnScreen); win.show();
        auto* lib=win.findChild<LibraryPage*>("library-page");
        QTRY_COMPARE_WITH_TIMEOUT(clipPaths(lib->list()),QStringList{original},5000);
        lib->select({original}); auto* review=lib->review();
        QTRY_VERIFY_WITH_TIMEOUT(review->ready(),6000);
        review->findChild<QDoubleSpinBox*>("quick-from")->setValue(0.5);
        review->findChild<QDoubleSpinBox*>("quick-to")->setValue(1.75);
        review->findChild<QPushButton*>("review-discord")->click();
        auto* dialog=win.findChild<CompressorDialog*>(); QVERIFY(dialog);
        auto* batch=win.findChild<DiscordBatch*>(); QVERIFY(batch);
        auto* start=dialog->findChild<QPushButton*>("compressor-start"); QVERIFY(start && start->isEnabled());
        QSignalSpy copy(batch,&DiscordBatch::shareReady), quality(batch,&DiscordBatch::highQualityReady);
        start->click();
        QTRY_COMPARE_WITH_TIMEOUT(copy.size(),1,15000);
        QTRY_VERIFY_WITH_TIMEOUT(!batch->running(),3000);
        QCOMPARE(quality.size(),1);
        const auto file=copy.first().first().toString();
        for (const auto& rendered : {file,quality.first().first().toString()}) {
            ClipReader reader(rendered,false); QVERIFY(qAbs(reader.info().durationMs-1250)<=80);
        }
        dialog->findChild<QPushButton*>("compressor-close")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(file),5000);
        QCOMPARE(digest(original),m_digest);
    }
    void studioFolderSwitch() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto dirA=directory.filePath("local"),dirB=directory.filePath("shared");
        const auto configPath=directory.filePath("config"); ConfigStore store(configPath);
        auto config=AppConfig::defaults(); config.libraryPath=dirA; config.screenshotSound=false;
        config.clipSavedNotification=false; QString error; QVERIFY2(store.save(config,error),qPrintable(error));
        for (const auto& root : {dirA,dirB}) {
            QVERIFY(QDir().mkpath(root+"/Screenshots/Jeu"));
            QImage shot(30,20,QImage::Format_RGB32); shot.fill(Qt::cyan);
            QVERIFY(shot.save(root+"/Screenshots/Jeu/test.png"));
            QVERIFY(QFile::copy(m_source,root+"/clip.mp4"));
        }
        MainWindow win(configPath); win.setAttribute(Qt::WA_DontShowOnScreen); win.show();
        auto* images=win.findChild<ClipListView*>("screenshot-library");
        auto* videos=win.findChild<ClipListView*>("clip-library");
        auto* folder=win.findChild<QLineEdit*>("libraryPath");
        auto* editor=win.findChild<ClipEditor*>();
        auto* dates=win.findChild<QComboBox*>("image-date");
        QVERIFY(images && videos && folder && dates);
        QTRY_COMPARE_WITH_TIMEOUT(clipPaths(images),QStringList{dirA+"/Screenshots/Jeu/test.png"},5000);
        win.setPage(MainWindow::Settings); folder->setText(dirB);
        win.setPage(MainWindow::Screenshots); dates->setCurrentIndex(2);
        emit editor->screenshotRequested(dirA+"/clip.mp4",500,{});
        QTRY_COMPARE_WITH_TIMEOUT(clipPaths(images).size(),2,7000);
        QCOMPARE(dates->currentIndex(),0); QCOMPARE(images->selectionModel()->selectedRows().size(),1);
        for (const auto& path:clipPaths(images)) QVERIFY(path.startsWith(dirA+"/Screenshots/"));
        win.resize(1600,1000);QTest::qWait(440);
        auto* preview=win.findChild<ReviewPane*>("photo-review");QTRY_VERIFY(preview->isVisible());
        auto* split=qobject_cast<QSplitter*>(preview->parentWidget());QVERIFY(split);
        QCOMPARE(split->orientation(),Qt::Horizontal);
        QVERIFY(preview->findChild<QPushButton*>("review-edit-image")->isVisible());
        QVERIFY(win.grab().save(previewPath("studio-captures.png")));
        win.resize(1100,710);QTRY_COMPARE(split->orientation(),Qt::Vertical);
        win.setPage(MainWindow::Settings); win.findChild<QPushButton*>("settings-revert")->click();
        QCOMPARE(QDir::fromNativeSeparators(folder->text()),dirA);
        folder->setText(dirB);
        auto* style=win.findChild<QComboBox*>("notification-style"); QVERIFY(style);
        style->setCurrentIndex(1);
        win.findChild<QPushButton*>("settings-save")->click(); win.setPage(MainWindow::Screenshots);
        QTRY_COMPARE_WITH_TIMEOUT(clipPaths(images),QStringList{dirB+"/Screenshots/Jeu/test.png"},5000);
        QTRY_COMPARE_WITH_TIMEOUT(clipPaths(videos),QStringList{dirB+"/clip.mp4"},5000);
        emit editor->screenshotRequested(dirB+"/clip.mp4",600,{});
        QTRY_COMPARE_WITH_TIMEOUT(clipPaths(images).size(),2,7000);
        for (const auto& path:clipPaths(images)) QVERIFY(path.startsWith(dirB+"/Screenshots/"));
        AppConfig check; QVERIFY(store.load(check,error)); QCOMPARE(check.libraryPath,dirB); QVERIFY(!check.studioNotification);
    }
    void studioInputAndRegion() {
        auto cfg=AppConfig::defaults(); QString error;
        QCOMPARE(cfg.regionHotkey,QStringLiteral("Print"));
        QCOMPARE(QKeySequence::fromString(cfg.regionHotkey)[0].key(),Qt::Key_Print);
        cfg.replayButtons=0x0300; cfg.regionHotkey="Ctrl+F7";
        AppConfig check; QVERIFY(AppConfig::fromJson(cfg.toJson(),check,error));
        QCOMPARE(check.replayButtons,0x0300); QCOMPARE(check.regionHotkey,QStringLiteral("Ctrl+F7"));
        cfg.regionHotkey=cfg.screenshotHotkey; QVERIFY(!cfg.validationErrors().isEmpty());
        cfg.regionHotkey.clear(); QVERIFY(cfg.validationErrors().isEmpty());
        cfg.replayButtons=3; QVERIFY(!cfg.validationErrors().isEmpty());
        auto legacy=AppConfig::defaults().toJson();
        legacy.insert("screenshots",QJsonObject{{"hotkey","Print"}});
        QVERIFY2(AppConfig::fromJson(legacy,check,error),qPrintable(error)); QVERIFY(check.regionHotkey.isEmpty());
        PadLatch latch; QVERIFY(!latch.press(0x300,0x300)); QVERIFY(!latch.press(0,0x300));
        QVERIFY(!latch.press(0x100,0x300)); QVERIFY(latch.press(0x300,0x300)); QVERIFY(!latch.press(0x300,0x300));
        QVERIFY(!latch.press(0x200,0x300)); QVERIFY(!latch.press(0x300,0x300));
        QVERIFY(!latch.press(-1,0x300)); QVERIFY(!latch.press(0x300,0x300)); QVERIFY(!latch.press(0,0x300)); QVERIFY(latch.press(0x4300,0x300));
        QCOMPARE(Gamepad::sonyMask(0x30,0xffff),0x300);
        QCOMPARE(Gamepad::sonyMask(0x03,4500),0x5009);
        QCOMPARE(Gamepad::sonyMask(0x0c,18000),0xa002);
        QCOMPARE(Gamepad::sonyMask(0x3300,0xffffffff),0xc0030);
        QCOMPARE(Gamepad::describe(0x1300,true),QStringLiteral("L1 + R1 + Croix"));
        QCOMPARE(Gamepad::describe(0x30000,true),QStringLiteral("L2 + R2"));
        Gamepad pad(nullptr);
        QSignalSpy learned(&pad,&Gamepad::learned);
        auto feed=[&](int slot,int state) {
            QVERIFY(QMetaObject::invokeMethod(&pad,"receive",Qt::DirectConnection,Q_ARG(int,slot),Q_ARG(int,state),Q_ARG(unsigned,0u)));
        };
        feed(0,0); feed(1,0); QCOMPARE(pad.connected(),2);
        pad.learn(true);
        feed(0,0x100); feed(1,0x200); feed(1,0); QCOMPARE(learned.size(),0);
        feed(0,0x300); feed(0,0x200); feed(0,0);
        QCOMPARE(learned.takeFirst().first().toInt(),0x300); QVERIFY(!pad.learning());
        pad.learn(true); feed(0,0x100); feed(0,-1);
        QCOMPARE(pad.connected(),1); QCOMPARE(learned.size(),0);
        feed(1,0x1000); feed(1,0); QCOMPARE(learned.takeFirst().first().toInt(),0x1000);
        feed(4,0); pad.learn(true);
        feed(4,Gamepad::sonyMask(0x30,0xffff)); feed(4,0);
        QCOMPARE(learned.takeFirst().first().toInt(),0x300); QVERIFY(pad.showingSony());
        QCOMPARE(Gamepad::describe(0x30300),QStringLiteral("LB + RB + LT + RT"));
        QCOMPARE(RegionCapture::nativeRect({120,80,-100,-50},{200,100},{300,150}),QRect(30,45,150,75));
        QCOMPARE(RegionCapture::nativeRect({-5,-8,300,200},{200,100},{250,125}),QRect(0,0,250,125));
        QVERIFY(RegionCapture::nativeRect({0,0,0,100},{200,100},{200,100}).isEmpty());
        QImage frozen(240,160,QImage::Format_RGB32); frozen.fill(Qt::darkBlue); frozen.setPixelColor(40,20,Qt::cyan);
        const auto make=[&] {
            auto* dialog=new RegionCapture(frozen,qApp->primaryScreen()); dialog->setAttribute(Qt::WA_DontShowOnScreen);
            dialog->resize(120,80); dialog->show(); return dialog;
        };
        auto* area=make(); QSignalSpy selected(area,&RegionCapture::selected);
        QTest::mousePress(area,Qt::LeftButton,{},QPoint(100,50));
        QTest::mouseRelease(area,Qt::LeftButton,{},QPoint(20,10));
        QCOMPARE(selected.count(),1); QCOMPARE(selected.first().first().value<QImage>(),frozen.copy(40,20,160,80));
        auto* cancel=make(); QSignalSpy rejected(cancel,&QDialog::rejected); QSignalSpy empty(cancel,&RegionCapture::selected);
        QTest::keyClick(cancel,Qt::Key_Escape); QCOMPARE(rejected.count(),1); QCOMPARE(empty.count(),0);
    }
    void panorama05LongVariableRateTimeline() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto file=directory.filePath("variable.mp4");
        QProcess encoder;
        encoder.start(QDir(QCoreApplication::applicationDirPath()).filePath("ffmpeg.exe"),
            {"-nostdin","-v","error","-f","lavfi","-i","testsrc2=s=320x180:r=30:duration=300",
             "-vf","select='if(mod(floor(t),2),1,not(mod(n,2)))'","-fps_mode","vfr","-threads","2",
             "-c:v","mpeg4","-bf","2","-g","60","-q:v","12","-an",file});
        QVERIFY(encoder.waitForFinished(30000));QVERIFY2(encoder.exitCode()==0,encoder.readAllStandardError().constData());
        std::atomic_bool stop{false};
        ClipReader reader(file,false);
        for(int at:{0,1000,120000,121000,298000,299000}) {
            const auto next=reader.adjacentFrame(at,1,stop);
            QVERIFY(qAbs(next-at-(at/1000%2?33:67))<=1);
            QVERIFY(qAbs(reader.adjacentFrame(next,-1,stop)-at)<=1);
        }
        int progress=0;
        auto analysis=analyzeClip(file,stop,std::nullopt,[&](const ClipAnalysis& portion){
            if(!portion.thumbnails.isEmpty()&&!portion.thumbnails.front().isNull())++progress;
        });
        QVERIFY(analysis.error.isEmpty());QVERIFY(progress>1);QCOMPARE(analysis.thumbnails.size(),36);
        const auto detail=timelineImages(file,stop,288000,3000,16);
        QCOMPARE(detail.size(),16);
        for(const auto& frame:detail)QVERIFY(!frame.isNull());
        stop=true;QVERIFY(timelineImages(file,stop,120000,3000,16).isEmpty());
    }
    void panorama05ShortcutsRoutingAndDrafts() {
        QTemporaryDir directory;QString error;
        auto settings=AppConfig::defaults();settings.libraryPath=directory.filePath("clips");
        settings.screenshotButtons=0x100;settings.replayButtons=0x300;
        QVERIFY(settings.validationErrors().join(" ").contains("chevauchent"));settings.replayButtons=0xc0;
        ThemeColors imported;
        QVERIFY(readThemeCode("CLIPS1-2-080F1E-FFAF90-EFF6FF-FFD581-0B172A",imported));
        QCOMPARE(imported.accentEnd,QColor("#ffd581"));QCOMPARE(imported.windowEnd,QColor("#0b172a"));
        settings.motion=3;settings.stopSoundId="Brume";settings.savedThemes={themeCode(themePresets().at(2).colors)};
        QVERIFY(ConfigStore(directory.path()).save(settings,error));
        AppConfig loaded;QVERIFY(ConfigStore(directory.path()).load(loaded,error));
        QCOMPARE(loaded.screenshotButtons,0x100);QCOMPARE(loaded.replayButtons,0xc0);
        QCOMPARE(loaded.motion,3);QCOMPARE(loaded.savedThemes,settings.savedThemes);QCOMPARE(loaded.stopSoundId,QString("Brume"));
        {
            SettingsPage page(loaded,ConfigStore(directory.path()).filePath());page.load();page.setSaved(loaded);
            page.setAttribute(Qt::WA_DontShowOnScreen);page.resize(1430,800);page.show();page.showTab(1);QCoreApplication::processEvents();
            auto* combo=page.findChild<QComboBox*>("destination-0");QVERIFY(combo&&combo->count()>=2);
            combo->setCurrentIndex(1);emit combo->activated(1);QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
            QCOMPARE(loaded.activeProfile()->sources[0].trackId,loaded.activeProfile()->tracks[1].id);
            for (const auto* name : {"route-0","route-1"}) {
                auto* route = page.findChild<QPushButton*>(name);
                QVERIFY(route);
                QTRY_VERIFY_WITH_TIMEOUT(route->isVisible(),1500);
            }
            QVERIFY(page.grab().save(previewPath("studio-routing.png")));
            auto* graph=page.findChild<QWidget*>("routing");
            QVERIFY(graph);
            QTest::mousePress(graph,Qt::LeftButton,Qt::NoModifier,QPoint(graph->width()-9,180));
            QTest::mouseRelease(graph,Qt::LeftButton,Qt::NoModifier,QPoint(graph->width()-9,64));
            QCOMPARE(loaded.activeProfile()->sources[0].trackId,loaded.activeProfile()->tracks[0].id);
            QCOMPARE(loaded.activeProfile()->sources[1].trackId,loaded.activeProfile()->tracks[1].id);
            page.showTab(3);QCoreApplication::processEvents();auto* model=page.findChild<QComboBox*>("pad-model");QVERIFY(model);
            for(int i=1;i<5;++i){model->setCurrentIndex(i);QVERIFY(page.grab().save(previewPath(QString("studio-pad-%1.png").arg(i))));}
            page.showTab(2);QCoreApplication::processEvents();page.findChild<QPushButton*>("saved-theme-1")->click();QCOMPARE(loaded.savedThemes.size(),4);
            QVERIFY(!loaded.savedThemes[1].isEmpty());QVERIFY(page.grab().save(previewPath("studio-appearance.png")));
        }
        const auto drafts=directory.filePath("drafts.json");
        {
            ClipEditor editor;editor.setAttribute(Qt::WA_DontShowOnScreen);editor.resize(1500,880);editor.show();editor.setDraftsFile(drafts);editor.openClip(m_source);
            QTRY_VERIFY_WITH_TIMEOUT(editor.ready(),6000);
            editor.findChild<QDoubleSpinBox*>("trim-start")->setValue(.5);editor.findChild<QDoubleSpinBox*>("trim-end")->setValue(1.75);
            editor.findChild<QPushButton*>("invert-trim")->click();QCOMPARE(editor.currentEdit().cuts.size(),1);
            editor.findChild<Segmented*>("editor-tabs")->setCurrentIndex(4);
            editor.findChild<QLineEdit*>("bookmark-label")->setText("Moment fort");editor.findChild<QPushButton*>("bookmark-add")->click();
            QCOMPARE(editor.markLabels().values().value(0),QString("Moment fort"));
            QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(drafts),3000);QVERIFY(editor.grab().save(previewPath("studio-bookmarks.png")));editor.release();
        }
        ClipEditor restored;restored.setDraftsFile(drafts);QVERIFY(restored.hasDraft(m_source));
        restored.openClip(m_source);QTRY_VERIFY_WITH_TIMEOUT(restored.ready(),6000);
        QCOMPARE(restored.currentEdit().cuts.size(),1);QCOMPARE(restored.currentEdit().cuts[0].fromMs,500);
        QCOMPARE(restored.currentEdit().cuts[0].toMs,1750);
        QCOMPARE(digest(m_source),m_digest);
    }
    void studioReviewAcrossBothViews() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto root=directory.path(); const auto configPath=directory.filePath("config"); ConfigStore store(configPath);
        auto config=AppConfig::defaults(); config.libraryPath=root; QString error; QVERIFY2(store.save(config,error),qPrintable(error));
        QStringList paths;
        const QStringList names={"Clutch 1v3","Arrêt décisif","Défuse au buzzer","Dépassement final","Ace en défense","But en ciseau","Remontée finale"};
        const QStringList games={"Nova Strike","Turbo Ball","Nova Strike","Skyline Rally","Nova Strike","Turbo Ball","Turbo Ball"};
        // Optional media for reviewing the same seven clips as the design study.
        const bool demo=qEnvironmentVariableIntValue("CLIPSAPP_STUDIO_DEMO")==1;
        const QTime times[]={{21,42},{20,15},{19,3},{17,48},{23,10},{22,31},{21,5}};
        for(int i=0;i<names.size();++i){
            QVERIFY(QDir(root).mkpath(games[i]));
            const auto path=root+"/"+games[i]+"/"+names[i]+".mp4"; paths.append(path);
            const auto source=demo ? QCoreApplication::applicationDirPath()+"/fixtures/"+QString::number(i)+".mp4" : m_source;
            QVERIFY(QFile::copy(source,path)); QFile file(path); QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(QDateTime(QDate::currentDate().addDays(i<4?0:-1),times[i]),QFileDevice::FileModificationTime));
        }
        MainWindow win(configPath); win.setAttribute(Qt::WA_DontShowOnScreen); win.resize(1600,1000); win.show();
        auto* lib=win.findChild<LibraryPage*>("library-page"); auto* list=lib->list(); auto* review=lib->review();
        QTRY_COMPARE_WITH_TIMEOUT(clipPaths(list).size(),7,5000);
        auto* period=win.findChild<QComboBox*>("clip-date"); QVERIFY(period);
        period->setCurrentIndex(2); QCOMPARE(clipPaths(list).size(),3); period->setCurrentIndex(0);
        if (demo && qEnvironmentVariableIntValue("CLIPSAPP_STUDIO_INSPECT")>0) {
            win.hide(); win.setAttribute(Qt::WA_DontShowOnScreen,false); win.setWindowTitle("Clipsapp Studio · Démonstration");
            win.resize(1360,840); win.show(); lib->select({paths[4]});
            QElapsedTimer elapsed; elapsed.start();
            while(win.isVisible() && elapsed.elapsed()<120000) QTest::qWait(50);
            return;
        }
        const auto original=digest(paths[4]);
        if(demo) review->marks=[&](const QString& path){return path==paths[4] ? QList<qint64>{18000} : QList<qint64>{};};
        list->selectPaths({paths[4]}); QTRY_VERIFY_WITH_TIMEOUT(review->ready(),6000);
        auto* from=review->findChild<QDoubleSpinBox*>("quick-from");
        auto* to=review->findChild<QDoubleSpinBox*>("quick-to");
        from->setValue(0.5); to->setValue(1.75); QVERIFY(review->trimmed());
        QCOMPARE(review->edit().startMs,500); QCOMPARE(review->edit().endMs,1750);
        const auto span=ReviewPane::around(30000,18000,12000); QCOMPARE(span.fromMs,12000); QCOMPARE(span.toMs,24000);
        QCOMPARE(ReviewPane::around(30000,1000,12000).fromMs,0);
        QCOMPARE(ReviewPane::around(30000,29999,12000).toMs,30000);
        QCOMPARE(ReviewPane::around(1500,1200,12000).toMs,1500);
        QVERIFY(!review->findChild<QPushButton*>("pin-clip"));QVERIFY(review->findChild<QPushButton*>("review-trash"));
        const int start=demo?12000:500, end=demo?24000:1750;
        if(demo){
            review->findChild<QPushButton*>("quick-reset")->click();
            review->findChild<QPushButton*>("quick-trim")->click();
            QCOMPARE(review->edit().startMs,start); QCOMPARE(review->edit().endMs,end);
            review->follow(18000);
        }
        QTest::qWait(demo?1400:350); QTest::qWait(100);
        auto* picture=review->findChild<QWidget*>("review-picture");auto* controls=review->findChild<QWidget*>("review-tools");
        QVERIFY(picture&&controls);QVERIFY(!picture->geometry().intersects(controls->geometry()));
        auto* file=win.findChild<QPushButton*>("file-selection-clips");
        QVERIFY(file && file->isVisible());QVERIFY(lib->findChild<QWidget*>("storage-usage")->isVisible());
        QCOMPARE(file->parentWidget(),lib->findChild<QWidget*>("library-sidebar"));
        QVERIFY(!win.findChild<QScrollArea*>("library-filters")->isAncestorOf(file));
        QVERIFY(review->findChild<QPushButton*>("review-bookmarks")->isVisible());
        const auto grid=win.grab();
        QVERIFY(grid.save(previewPath("studio-grid.png")));
        if (demo) {
            auto* area=new RegionCapture(grid.toImage(),qApp->primaryScreen());
            area->setAttribute(Qt::WA_DontShowOnScreen);
            area->resize(win.size()); area->show();
            QTest::mousePress(area,Qt::LeftButton,{},QPoint(980,275));
            QMouseEvent moved(QEvent::MouseMove,QPointF(1430,552),QPointF(1430,552),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
            QCoreApplication::sendEvent(area,&moved);
            QVERIFY(area->grab().save(previewPath("studio-zone.png")));
            area->reject();
        }
        lib->setGridView(false); QCOMPARE(lib->selectedPaths(),QStringList{paths[4]});
        QTest::qWait(150); QVERIFY(win.grab().save(previewPath("studio-list.png")));
        win.resize(980,650); QTest::qWait(150); QCOMPARE(win.width(),980);
        QVERIFY(win.grab().save(previewPath("studio-compact.png")));
        lib->select({paths[0]}); QTRY_VERIFY_WITH_TIMEOUT(review->path()==paths[0] && review->ready(),6000);
        QVERIFY(!review->findChild<QPushButton*>("compare-still"));
        win.resize(1440,900);lib->select({paths[0],paths[4]});QTRY_VERIFY(!review->isVisible());
        QVERIFY(win.findChild<QWidget*>("library-selection-bar")->isVisible());
        lib->select({paths[4]}); QTRY_VERIFY_WITH_TIMEOUT(review->path()==paths[4] && review->ready(),6000);
        QCOMPARE(review->edit().startMs,start); QCOMPARE(review->edit().endMs,end);
        review->findChild<QPushButton*>("review-discord")->click();
        QTRY_VERIFY(win.findChild<CompressorDialog*>()); win.findChild<CompressorDialog*>()->reject();
        QTRY_VERIFY(!win.findChild<CompressorDialog*>());
        review->findChild<QPushButton*>("review-edit")->click();
        auto* editor=win.findChild<ClipEditor*>(); QTRY_VERIFY_WITH_TIMEOUT(editor->ready(),5000);
        QCOMPARE(editor->currentEdit().startMs,start); QCOMPARE(editor->currentEdit().endMs,end);
        QVERIFY(!review->ready()); win.setPage(MainWindow::Library); lib->select({paths[1],paths[2]}); QTest::qWait(220);
        QVERIFY(!review->isVisible()); QVERIFY(win.findChild<QWidget*>("library-selection-bar")->isVisible());
        QCOMPARE(digest(paths[4]),original);
        if(demo){
            win.resize(1600,1000);win.showChangelog();QTest::qWait(550);
            QVERIFY(win.grab().save(previewPath("studio-journal.png")));
            win.setPage(MainWindow::Compressor);
            for(int i:{0,2,3}){
                if(auto* check=win.findChild<QCheckBox*>(QStringLiteral("heaviest-check-%1").arg(i)))check->click();
            }
            QTest::qWait(550);QVERIFY(win.grab().save(previewPath("studio-compression.png")));
            win.setPage(MainWindow::Settings);
            for(int tab:{0,1,2,3,4,5}){
                win.findChild<QPushButton*>(QStringLiteral("settings-tab-%1").arg(tab))->click();
                QTest::qWait(500);
                QVERIFY(win.grab().save(previewPath(QStringLiteral("studio-settings-%1.png").arg(tab))));
            }
        }
    }
    void showsTheLibraryAsThumbnailsOrAsAList() {
        const auto configPath = m_directory.filePath("lab-shell-config"); ConfigStore store(configPath); auto config = AppConfig::defaults(); config.libraryPath = m_directory.path(); QString error; QVERIFY2(store.save(config, error), qPrintable(error));
        MainWindow window(configPath); window.setAttribute(Qt::WA_DontShowOnScreen); window.show();
        auto* list = window.findChild<ClipListView*>("clip-library"); QVERIFY(list); QTRY_VERIFY_WITH_TIMEOUT(clipPaths(list).contains(m_source), 3000);
        QCOMPARE(window.findChild<QWidget*>("sidebar")->width(), 90); QVERIFY(window.findChild<QWidget*>("replay-switch")->isVisible()); QVERIFY(window.findChild<QWidget*>("record-switch")->isVisible());
        QVERIFY(!window.findChild<QWidget*>("record-toggle")); QVERIFY(!window.findChild<QPushButton*>("replay-primary")->isEnabled());
        auto* view = window.findChild<Segmented*>("library-view"); QVERIFY(view && view->isVisible()); QCOMPARE(view->currentIndex(), 0); QVERIFY(list->isWrapping());
        QVERIFY(!window.findChild<QWidget*>("library-panel")); QVERIFY(window.findChild<QWidget*>("library-filters")->isVisible());
        const auto index = list->clips()->index(list->rowOf(m_source), 0); list->scrollTo(index); list->viewport()->grab();
        auto* cache = window.findChild<ThumbnailCache*>(); QVERIFY(cache); const auto key = index.data(ClipRole::Key).toString();
        // The previews are read larger than those of the list of Clipsapp: a card shows them at its width.
        QTRY_VERIFY_WITH_TIMEOUT(cache->preview(key) && !cache->preview(key)->image.isNull(), 5000); QVERIFY(cache->preview(key)->image.width() > 128);
        // Full-width, non-selectable group headings start a fresh row.
        {const auto* clips=list->clips();
         QVERIFY(clips->index(0,0).data(ClipRole::Header).toBool());
         QVERIFY(!clips->flags(clips->index(0,0)).testFlag(Qt::ItemIsSelectable));
         QVERIFY(list->visualRect(clips->index(1,0)).top()>list->visualRect(clips->index(0,0)).bottom());}
        list->selectPaths({m_source}); QVERIFY(window.findChild<QWidget*>("library-selection-bar")->isHidden());QTRY_VERIFY(window.findChild<ReviewPane*>("clip-review")->isVisible()); QTest::qWait(50); QVERIFY(window.grab().save(previewPath("lab-library-grid.png")));
        // The list takes the whole width of the page: what is selected has the same floating bar as the large thumbnails, from one clip on.
        view->setCurrentIndex(1); QVERIFY(!list->isWrapping()); auto* selectionBar = window.findChild<QWidget*>("library-selection-bar"); QVERIFY(selectionBar->isHidden());QTRY_VERIFY(window.findChild<ReviewPane*>("clip-review")->isVisible());
        QCOMPARE(clipPaths(list).contains(m_source), true); QCOMPARE(list->selectedPaths(), QStringList{m_source}); QCOMPARE(window.findChild<QLabel*>("library-selection-count")->text(), QStringLiteral("1 clip sélectionné"));
        { auto* page = selectionBar->parentWidget(); QCOMPARE(selectionBar->width(), page->width() - 40 - page->findChild<QWidget*>("library-sidebar")->width()); QVERIFY(list->width() >= 330); QVERIFY(page->findChild<ReviewPane*>()); }
        list->clearSelection(); QVERIFY(selectionBar->isHidden()); list->selectPaths({m_source}); QVERIFY(selectionBar->isHidden());QTRY_VERIFY(window.findChild<ReviewPane*>("clip-review")->isVisible());
        QTest::qWait(50); QVERIFY(window.grab().save(previewPath("lab-library-list.png")));
        // The bar compresses the clip: the window that opens asks what for, and nothing is chosen for the user.
        { auto* compress = window.findChild<QPushButton*>("review-compress"); QVERIFY(compress && compress->isVisible()); QCOMPARE(compress->text(), QStringLiteral("Compresser")); compress->click();
          auto* dialog = window.findChild<CompressorDialog*>(); QVERIFY(dialog); QVERIFY(!dialog->findChild<QPushButton*>("compressor-goal-space")->isChecked()); QVERIFY(!dialog->findChild<QPushButton*>("compressor-goal-discord")->isChecked());
          QVERIFY(!dialog->findChild<QPushButton*>("compressor-start")->isEnabled()); dialog->reject(); QTRY_VERIFY_WITH_TIMEOUT(!window.findChild<CompressorDialog*>(), 3000); }
        window.resize(980, 650); QTest::qWait(100); QVERIFY(window.grab().save(previewPath("lab-library-list-compact.png")));
        view->setCurrentIndex(0); QTest::qWait(100); QVERIFY(window.grab().save(previewPath("lab-library-grid-compact.png"))); view->setCurrentIndex(1);
        // The way the library is shown is kept for the next launch.
        AppConfig kept = AppConfig::defaults(); QString loadError; ConfigStore(configPath).load(kept, loadError); QCOMPARE(kept.clipsView, QStringLiteral("list")); QCOMPARE(kept.screenshotsView, QStringLiteral("grid"));
        // The other pages in the same clothes: the compressor, and the settings of the capture with their list and their summary.
        window.resize(1220, 820); window.setPage(MainWindow::Compressor); QTest::qWait(250); QVERIFY(window.grab().save(previewPath("lab-compressor.png")));
        window.setPage(MainWindow::Settings); QTest::qWait(80); QVERIFY(window.findChild<QWidget*>("settings-summary")->isVisible()); QVERIFY(!window.findChild<QLabel*>("summary-buffer")->text().isEmpty());
        QVERIFY(window.grab().save(previewPath("lab-settings-capture.png")));
        // The section being read is lit in the list: the one clicked, then the one the page is scrolled to.
        { const auto entry = [&](int index) { return window.findChild<QPushButton*>(QStringLiteral("settings-anchor-%1").arg(index)); }; auto* bar = window.findChild<QScrollArea*>("settings-capture-scroll")->verticalScrollBar();
          QVERIFY(entry(0)->isChecked());entry(2)->click();
          QTRY_VERIFY_WITH_TIMEOUT(bar->value()>0,2000);QTest::qWait(250);QVERIFY(entry(2)->isChecked());
          bar->setValue(0);QVERIFY(entry(0)->isChecked());
          window.findChild<QPushButton*>("settings-tab-3")->click();QVERIFY(window.findChild<QWidget*>("pad-diagram")->isVisible());
          QTest::qWait(420);QVERIFY(window.grab().save(previewPath("lab-settings-shortcuts.png")));window.findChild<QPushButton*>("settings-tab-0")->click();
          // The source, image and replay share a row in wide mode. The redundant summary disappears on compact screens.
          auto* summary = window.findChild<QWidget*>("settings-summary"); auto* target = window.findChild<QWidget*>("video-target");
          window.resize(980, 650); QTest::qWait(120); QVERIFY(!summary->isVisible()); QVERIFY(window.grab().save(previewPath("lab-settings-capture-compact.png")));
          window.resize(1920, 1040); QTest::qWait(150); QVERIFY(summary->isVisible()); QVERIFY(summary->mapTo(&window, QPoint()).x() + summary->width() < window.width() - 100);
          auto* image=window.findChild<QWidget*>("resolution-1080");
          auto* duration=window.findChild<QWidget*>("replay-duration");
          QVERIFY(target->mapTo(&window, QPoint()).x()+target->width()<image->mapTo(&window,QPoint()).x());
          QVERIFY(image->mapTo(&window,QPoint()).x()<duration->mapTo(&window,QPoint()).x());
          QVERIFY(!entry(0)->isVisible()); QVERIFY(window.grab().save(previewPath("lab-settings-capture-wide.png")));
          window.findChild<QPushButton*>("settings-tab-2")->click(); QTest::qWait(440); QVERIFY(window.grab().save(previewPath("lab-settings-general-wide.png")));
          window.findChild<QPushButton*>("settings-tab-1")->click(); QTest::qWait(440); QVERIFY(window.grab().save(previewPath("lab-settings-audio-wide.png")));
          window.findChild<QPushButton*>("settings-tab-0")->click(); window.resize(1220, 820); QTest::qWait(120); }
        window.findChild<QPushButton*>("settings-tab-1")->click(); QVERIFY(!window.findChild<QPushButton*>("settings-anchor-0")->isVisible()); QTest::qWait(80); QVERIFY(window.grab().save(previewPath("lab-settings-audio.png")));
        window.findChild<QPushButton*>("settings-tab-2")->click(); QTest::qWait(80); QVERIFY(window.grab().save(previewPath("lab-settings-general.png")));
        // The editor, in the window: its side folds, the volumes are a mixer in it, and what exports stays at its foot.
        window.setPage(MainWindow::Library); emit list->openRequested(m_source);
        auto* timeline = window.findChild<ClipTimeline*>(); QVERIFY(timeline); QTRY_VERIFY_WITH_TIMEOUT(timeline->hasAnalysis(), 5000);
        QVERIFY(window.findChild<QSlider*>("track-volume-0")->isVisible()); QVERIFY(window.findChild<QPushButton*>("export-clip")->isVisible());
        // The timeline is as wide as the window, the volume of a track with its name; the picture and the side stand above it.
        { auto* editor = window.findChild<ClipEditor*>(); auto* canvas = editor->findChild<VideoCanvas*>(); auto* side = editor->findChild<QWidget*>("editorSide"); QVERIFY(side && side->isVisible());
          QVERIFY(timeline->width() > editor->width() - 40); QVERIFY(canvas->mapTo(editor, QPoint()).y() + canvas->height() <= timeline->mapTo(editor, QPoint()).y()); QVERIFY(side->mapTo(editor, QPoint()).y() + side->height() <= timeline->mapTo(editor, QPoint()).y());
          QVERIFY(window.findChild<QSlider*>("track-volume-0")->parentWidget()->parentWidget()->parentWidget() == timeline);
          // What exports is in the bar of the title, whatever the side shows.
          auto* bar = window.findChild<QPushButton*>("editor-back")->parentWidget(); for (const char* name : {"export-format", "export-weight", "export-clip"}) QCOMPARE(window.findChild<QWidget*>(name)->parentWidget(), bar); }
        // The side shows one page at a time.
        { auto* tabs = window.findChild<Segmented*>("editor-tabs"); QVERIFY(tabs && tabs->isVisible()); auto* start = window.findChild<QWidget*>("trim-start"); auto* shape = window.findChild<QWidget*>("crop-ratio-0");
          QVERIFY(start->isVisible()); QVERIFY(!shape->isVisible()); tabs->setCurrentIndex(1); QVERIFY(shape->isVisible()); QVERIFY(!start->isVisible());
          QTest::qWait(60); QVERIFY(window.grab().save(previewPath("lab-editor-app-crop.png")));
          tabs->setCurrentIndex(2); QVERIFY(window.findChild<QWidget*>("export-audio-summary")->isVisible()); QVERIFY(!shape->isVisible()); QTest::qWait(60); QVERIFY(window.grab().save(previewPath("lab-editor-app-sound.png")));
          tabs->setCurrentIndex(3); QTest::qWait(60); QVERIFY(window.grab().save(previewPath("lab-editor-app-facts.png"))); tabs->setCurrentIndex(0); QVERIFY(start->isVisible()); }
        // The whole clip is drawn on its line while the timeline shows a part of it only.
        { auto* overview = window.findChild<QWidget*>("timeline-overview"); QVERIFY(overview && !overview->isVisible()); timeline->setZoom(4); QVERIFY(overview->isVisible());
          QCOMPARE(overview->mapTo(timeline->parentWidget(), QPoint()).x(), timeline->mapTo(timeline->parentWidget(), QPoint()).x() + timeline->headerWidth() + 12);
          QTest::qWait(60); QVERIFY(window.grab().save(previewPath("lab-editor-app-zoomed.png"))); timeline->setZoom(1); QVERIFY(!overview->isVisible()); }
        QTest::qWait(80); QVERIFY(window.grab().save(previewPath("lab-editor-app.png")));
        // What undoes a change ends the row of tools, under the picture; the tools stand in its middle.
        { auto* undo = window.findChild<QPushButton*>("editor-undo"); auto* cutTool = window.findChild<QPushButton*>("cut-here"); auto* row = undo->parentWidget()->parentWidget(); QVERIFY(undo->isVisible());
          QCOMPARE(cutTool->parentWidget()->parentWidget(), row); QVERIFY(undo->mapTo(row, QPoint()).x() > cutTool->mapTo(row, QPoint()).x());
          const auto middle = [&] { return cutTool->parentWidget()->mapTo(row, QPoint()).x() + cutTool->parentWidget()->width() / 2; }; QTRY_VERIFY2_WITH_TIMEOUT(std::abs(middle() - row->width() / 2) <= 6, qPrintable(QString::number(middle())), 2000); }
        // The grip gives the timeline less height, then all of it back.
        { auto* grip = window.findChild<QWidget*>("editor-grip"); QVERIFY(grip && grip->isVisible()); const int tall = timeline->height(); QVERIFY(tall >= timeline->preferredHeight());
          QTest::mousePress(grip, Qt::LeftButton, Qt::NoModifier, {20, 5}); QTest::mouseMove(grip, {20, 65}); QTest::mouseRelease(grip, Qt::LeftButton, Qt::NoModifier, {20, 65});
          QTRY_VERIFY(timeline->height() < tall); QTest::mouseDClick(grip, Qt::LeftButton, Qt::NoModifier, {20, 5}); QTRY_COMPARE(timeline->height(), tall); }
        // Held on a track and moved up or down, the pointer sets its volume; a click there still moves the reading.
        { auto* level = window.findChild<QSlider*>("track-volume-1"); auto* mute = timeline->findChild<QWidget*>("track-mute-1"); QVERIFY(level && mute); QCOMPARE(level->value(), 100);
          const int x = timeline->headerWidth() + 220, y = mute->mapTo(timeline, mute->rect().center()).y(); QSignalSpy sought(timeline, &ClipTimeline::seekRequested);
          QTest::mousePress(timeline, Qt::LeftButton, Qt::NoModifier, {x, y}); QVERIFY(sought.isEmpty()); QTest::mouseMove(timeline, {x, y - 30}); QCOMPARE(level->value(), 130);
          QTest::qWait(60); QVERIFY(window.grab().save(previewPath("lab-editor-level.png")));
          QTest::mouseMove(timeline, {x + 40, y + 50}); QCOMPARE(level->value(), 50); QTest::mouseMove(timeline, {x, y + 2}); QCOMPARE(level->value(), 100); QTest::mouseMove(timeline, {x, y + 50});
          QTest::mouseRelease(timeline, Qt::LeftButton, Qt::NoModifier, {x, y + 50}); QVERIFY(sought.isEmpty()); QCOMPARE(qRound(window.findChild<ClipEditor*>()->currentEdit().tracks[1].volume * 100), 50); QCOMPARE(window.findChild<QSlider*>("track-volume-0")->value(), 100);
          QTest::mouseClick(timeline, Qt::LeftButton, Qt::NoModifier, {x, y}); QCOMPARE(sought.size(), 1); QCOMPARE(level->value(), 50);
          // Moved along the clip first, the pointer moves the reading and leaves the volume alone.
          QTest::mousePress(timeline, Qt::LeftButton, Qt::NoModifier, {x, y}); QTest::mouseMove(timeline, {x + 30, y + 1}); QTest::mouseMove(timeline, {x + 30, y - 25}); QTest::mouseRelease(timeline, Qt::LeftButton, Qt::NoModifier, {x + 30, y - 25});
          QVERIFY(sought.size() > 1); QCOMPARE(level->value(), 50); }
        // A tip as it is shown: its name and its key, then each value on its line.
        for (const auto& [name, text] : {std::pair<const char*, QString>{"lab-tooltip.png", window.findChild<Segmented*>("export-weight")->toolTip()}, {"lab-tooltip-key.png", QStringLiteral("Annuler la dernière modification (Ctrl + Z)")},
                {"lab-tooltip-text.png", QStringLiteral("Démarrez le replay pour pouvoir sauvegarder ses dernières secondes")}, {"lab-tooltip-tool.png", window.findChild<QPushButton*>("cut-here")->toolTip()}}) {
            QVERIFY(!text.isEmpty()); QVERIFY(shownTip(text).startsWith(QStringLiteral("<qt>"))); QVERIFY(!shownTip(text).contains(QLatin1Char('{')));
            QLabel sample(shownTip(text)); sample.setAttribute(Qt::WA_DontShowOnScreen); sample.setWordWrap(true); sample.setStyleSheet(themed(QStringLiteral("background: {raised}; color: {text}; border: 1px solid {lineStrong}; padding: 8px 11px; font-size: 12px;")));
            sample.adjustSize(); sample.show(); QVERIFY(sample.grab().save(previewPath(QString::fromLatin1(name))));
        }
        window.resize(980, 650); QTest::qWait(120); QVERIFY(window.findChild<QPushButton*>("export-clip")->isVisible()); QVERIFY(window.grab().save(previewPath("lab-editor-app-compact.png")));
        window.findChild<QPushButton*>("editor-back")->click();
        // The same pages in a theme with its gradients: every color of the new design comes from the theme.
        const auto usual = qScopeGuard([] { applyColors(ThemeColors{}); });
        applyColors(themePresets().at(1).colors); window.resize(1220, 820); view->setCurrentIndex(0); QTest::qWait(200); QVERIFY(window.grab().save(previewPath("lab-library-grid-violet.png")));
        emit list->openRequested(m_source); QTRY_VERIFY_WITH_TIMEOUT(timeline->hasAnalysis(), 5000); QTest::qWait(200); QVERIFY(window.grab().save(previewPath("lab-editor-violet.png")));
        window.findChild<QPushButton*>("editor-back")->click(); window.setPage(MainWindow::Settings); window.findChild<QPushButton*>("settings-tab-0")->click(); QTest::qWait(150); QVERIFY(window.grab().save(previewPath("lab-settings-violet.png")));
        applyColors(themePresets().at(2).colors); window.setPage(MainWindow::Library); view->setCurrentIndex(1); list->selectPaths({m_source}); QTest::qWait(200); QVERIFY(window.grab().save(previewPath("lab-library-list-amber.png")));
        window.close();
    }
    void libraryClassifiesSelectionsReusesCategoriesAndDeletesOnlyVisibleSelectedClips() {
        QTemporaryDir directory; const auto library = directory.filePath("clips"); QVERIFY(QDir().mkpath(library));
        const QStringList names{"Alpha", "Bravo", "Charlie"}; QStringList paths;
        for (const auto& name : names) { const auto path = QDir(library).filePath(name + ".mp4"); QVERIFY(QFile::copy(m_source, path)); paths.append(path); }
        ConfigStore store(directory.filePath("config")); auto config = AppConfig::defaults(); config.libraryPath = library; QString error; QVERIFY(store.save(config, error));
        MainWindow window(directory.filePath("config"), nullptr, [&](const QString& path, QString&) { return QFile::rename(path, directory.filePath(QFileInfo(path).fileName() + ".test-trash")); });
        window.setAttribute(Qt::WA_DontShowOnScreen); window.show(); auto* list = window.findChild<ClipListView*>("clip-library"); QTRY_COMPARE_WITH_TIMEOUT(clipPaths(list).size(), 3, 3000);
        const auto gameOf = [&](const QString& path) { return list->clips()->index(list->rowOf(path), 0).data(ClipRole::Game).toString(); };
        // The safe answer of the trash dialog is the default; the test answers it from inside its event loop.
        bool safeDefault = false; QStringList asked;
        const auto answerTrash = [&](bool confirm, bool permanent = false) { QTimer::singleShot(0, &window, [&, confirm, permanent] {
            auto* dialog = window.findChild<QDialog*>("delete-clips-prompt"); if (!dialog) return;
            asked = dialog->property("names").toStringList(); safeDefault = dialog->findChild<QPushButton*>("trash-keep")->isDefault() && !dialog->findChild<QPushButton*>("trash-confirm")->isDefault();
            // The trash is the way unless the box asks otherwise; it is never ticked by itself.
            auto* forGood = dialog->findChild<QCheckBox*>("trash-permanent"); safeDefault = safeDefault && forGood && !forGood->isChecked();
            if (permanent) { forGood->setChecked(true); dialog->layout()->activate(); safeDefault = safeDefault && dialog->findChild<QPushButton*>("trash-confirm")->text() == QStringLiteral("Supprimer définitivement"); dialog->grab().save(previewPath("trash-dialog-permanent.png")); }
            if (asked.size() == 2) dialog->grab().save(previewPath("trash-dialog.png"));
            dialog->findChild<QPushButton*>(confirm ? "trash-confirm" : "trash-keep")->click();
        }); };
        list->selectPaths({paths[0], paths[1]}); auto* classify = window.findChild<QPushButton*>("classify-clip"); QVERIFY(classify->isEnabled()); classify->click();
        auto* popup = window.findChild<LibraryPage*>("library-page")->findChild<ClassifyPopup*>(); QVERIFY(popup); QVERIFY(!popup->isHidden()); auto* game = popup->findChild<QLineEdit*>("classify-game"); auto* suggestions = popup->findChild<QListWidget*>(); QVERIFY(game); QVERIFY(suggestions);
        QCOMPARE(popup->findChild<QLabel*>("classify-note")->text(), QStringLiteral("Les fichiers vont dans le dossier du jeu."));
        game->setText("FIFA 27"); QCOMPARE(suggestions->item(0)->text(), QStringLiteral("Créer « FIFA 27 »")); QTest::keyClick(game, Qt::Key_Return); QVERIFY(popup->isHidden());
        // The files go into the folder of the game, made for them.
        const auto filed = [&](int index) { return QDir(library).filePath("FIFA 27/" + names[index] + ".mp4"); };
        // The destination may be visible while the worker still removes the old entry.
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(filed(0)) && QFile::exists(filed(1)) &&
                                 !QFile::exists(paths[0]) && !QFile::exists(paths[1]), 5000);
        QCOMPARE(digest(filed(0)),m_digest); QCOMPARE(digest(filed(1)),m_digest); QVERIFY(QFile::exists(paths[2]));
        const auto toastText = [&window] { const auto* text = window.findChild<QLabel*>("toast-text"); return text ? text->text() : QString(); };
        QTRY_COMPARE_WITH_TIMEOUT(toastText(), QStringLiteral("Les fichiers sont dans le dossier « FIFA 27 »."), 3000);
        paths[0] = filed(0); paths[1] = filed(1);
        QTRY_COMPARE_WITH_TIMEOUT(gameOf(paths[0]), QString("FIFA 27"), 3000); QCOMPARE(gameOf(paths[1]), QString("FIFA 27")); QTRY_COMPARE_WITH_TIMEOUT(list->selectedPaths().size(), 2, 3000);
        // An existing category is offered first and applied with Enter alone.
        list->selectPaths({paths[2]}); classify->click(); QVERIFY(!popup->isHidden()); QVERIFY(game->text().isEmpty());
        // The popup is as tall as its list at each keystroke: its foot never runs over the games, longer list or shorter.
        const auto* note = popup->findChild<QLabel*>("classify-note");
        const auto fits = [&] { QCoreApplication::processEvents(); return suggestions->geometry().bottom() < note->geometry().top() && popup->rect().contains(note->geometry()) && popup->height() == popup->layout()->totalSizeHint().height(); };
        QCOMPARE(suggestions->count(), 2); QVERIFY(fits()); game->setText("FIFA"); QCOMPARE(suggestions->count(), 3); QVERIFY(fits()); game->clear(); QCOMPARE(suggestions->count(), 2); QVERIFY(fits());
        QCOMPARE(suggestions->item(0)->text(), QString("FIFA 27")); QCOMPARE(suggestions->currentRow(), 0); QTest::qWait(50); QVERIFY(window.grab().save(previewPath("library-classify.png"))); QTest::keyClick(game, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(filed(2)), 5000); paths[2] = filed(2);
        QTRY_COMPARE_WITH_TIMEOUT(gameOf(paths[2]), QString("FIFA 27"), 3000);
        // The result is announced by a notification, bottom right, above the selection bar.
        auto* toast = window.findChild<QLabel*>("toast-title"); QVERIFY(toast); QTest::qWait(50); QVERIFY(window.grab().save(previewPath("library-toast.png")));
        LibraryLabels labels(directory.filePath("config/library-tags.json")); QVERIFY(labels.load(error)); for (const auto& path : paths) QCOMPARE(labels.gameFor(path, {}), QString("FIFA 27"));
        // The filters above the list offer the game with its count and filter on a click; « Tous » shows every clip again.
        const auto chip = [&window](const QString& text) -> QPushButton* { for (auto* button : window.findChild<QWidget*>("library-filters")->findChildren<QPushButton*>()) if (button->text() == text && button->isVisible()) return button; return nullptr; };
        QTRY_VERIFY(chip("FIFA 27")); chip("FIFA 27")->click(); QCOMPARE(clipPaths(list).size(), 3); QTRY_VERIFY(chip("Tous les clips")); chip("Tous les clips")->click();
        auto* remove = window.findChild<QPushButton*>("delete-library-clips"); list->selectPaths({paths[0], paths[1]});
        auto* protect=window.findChild<QPushButton*>("protect-clips");
        QVERIFY(protect);protect->click();QVERIFY(protect->property("protected").toBool());
        remove->click();QCOMPARE(asked.size(),0);protect->click();QVERIFY(!protect->property("protected").toBool());
        answerTrash(false); remove->click(); QVERIFY(safeDefault); QCOMPARE(asked.size(), 2);
        answerTrash(true);remove->click();list->setFocus();
        QTest::keyClick(list,Qt::Key_Z,Qt::ControlModifier);QCoreApplication::processEvents();
        for(auto* toast:window.findChildren<QWidget*>("toast"))QVERIFY(!toast->property("pendingTrash").toBool() || !toast->isVisible());
        for (const auto& path : paths) QCOMPARE(digest(path), m_digest);
        list->selectPaths(paths); auto* search = window.findChild<QLineEdit*>("library-search");
        QVERIFY(search); search->setText("Alpha"); QCOMPARE(clipPaths(list), QStringList{paths[0]}); QCOMPARE(window.findChild<QLabel*>("library-selection-count")->text(), QStringLiteral("1 clip sélectionné"));
        answerTrash(true); remove->click();
        QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(paths[0]), 8500); QCOMPARE(asked, QStringList{"Alpha.mp4"}); QVERIFY(QFile::exists(directory.filePath("Alpha.mp4.test-trash")));
        QCOMPARE(digest(paths[1]), m_digest); QCOMPARE(digest(paths[2]), m_digest);
        search->clear(); QTRY_COMPARE_WITH_TIMEOUT(clipPaths(list).size(), 2, 5000); emit list->openRequested(paths[1]);
        auto* player = window.findChild<ClipPlayer*>(); QTRY_VERIFY_WITH_TIMEOUT(player->snapshot().loaded, 5000);
        auto* deleteInEditor = window.findChild<QPushButton*>("delete-editor-clip"); QTRY_VERIFY_WITH_TIMEOUT(deleteInEditor->isEnabled(), 5000);
        // Deleted for good: the trash operation is not even asked.
        answerTrash(true, true); deleteInEditor->click(); QVERIFY(safeDefault);
        QTRY_COMPARE_WITH_TIMEOUT(clipPaths(list).size(), 1, 5000); QVERIFY(!player->snapshot().loaded); QVERIFY(!QFile::exists(paths[1])); QVERIFY(!QFile::exists(directory.filePath("Bravo.mp4.test-trash"))); QCOMPARE(digest(paths[2]), m_digest);
        // The edited copy inherits its category. Its original only leaves through the
        // banner, then the trash dialog. All file moves here use the isolated test operation.
        emit list->openRequested(paths[2]);
        QTRY_VERIFY_WITH_TIMEOUT(player->snapshot().loaded, 5000);
        auto* editor = window.findChild<ClipEditor*>(); auto* width = editor->findChild<QSpinBox*>("crop-width");
        // Decoder readiness precedes the editor's queued initialization. Wait
        // for the controls before changing the crop, just as a user must.
        QTRY_VERIFY_WITH_TIMEOUT(width->isEnabled() && width->value() == 320, 5000); width->setValue(160);
        const auto edited = QDir(library).filePath("Charlie-edited.mp4"); QVERIFY2(editor->exportTo(edited, error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(!editor->findChild<QWidget*>("export-banner")->isHidden(), 10000); QVERIFY(QFile::exists(paths[2])); QVERIFY(QFile::exists(edited));
        QTRY_COMPARE_WITH_TIMEOUT(clipPaths(list).size(), 2, 5000); QVERIFY(labels.load(error)); QCOMPARE(labels.gameFor(edited, {}), QString("FIFA 27"));
        answerTrash(true); editor->findChild<QPushButton*>("trash-original")->click(); QCOMPARE(asked, QStringList{"Charlie.mp4"});
        QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(paths[2]) && QFile::exists(edited) && clipPaths(list) == QStringList{edited}, 10000);
        QVERIFY(!player->snapshot().loaded); QVERIFY(labels.load(error)); QCOMPARE(labels.gameFor(edited, {}), QString("FIFA 27")); QCOMPARE(labels.gameFor(paths[2], "removed"), QString("removed")); window.close();
    }
    void classifyingMovesTheFilesAndTakesThemBackWhereTheyWere() {
        QTemporaryDir directory; const auto library = directory.filePath("clips");
        for (const auto* folder : {"Clips", "dead by daylight"}) QVERIFY(QDir().mkpath(QDir(library).filePath(folder)));
        const auto alpha = QDir(library).filePath("Clips/Alpha.mp4"), bravo = QDir(library).filePath("Clips/Bravo.mp4"), capture = QDir(library).filePath("Clips/Capture.mp4");
        for (const auto& path : {alpha, bravo, capture}) QVERIFY(QFile::copy(m_source, path));
        ConfigStore store(directory.filePath("config")); auto config = AppConfig::defaults(); config.libraryPath = library; QString error; QVERIFY(store.save(config, error));
        // Classified by an earlier version, a file stayed where it was: once the lists are read, it goes to the folder of its game.
        { LibraryLabels labels(directory.filePath("config/library-tags.json")); QVERIFY(labels.load(error)); QVERIFY(labels.setGame(capture, "Grand Theft Auto VI", error)); }
        MainWindow window(directory.filePath("config"));
        window.setAttribute(Qt::WA_DontShowOnScreen); window.show(); auto* list = window.findChild<ClipListView*>("clip-library");
        const auto gameOf = [&](const QString& path) { return list->clips()->index(list->rowOf(path), 0).data(ClipRole::Game).toString(); };
        const auto captured = QDir(library).filePath("Grand Theft Auto VI/Capture.mp4");
        const auto shown = [&window](const QString& text) { for (auto* label : window.findChildren<QLabel*>()) if ((label->objectName() == "toast-title" || label->objectName() == "toast-text") && label->text() == text) return true; return false; };
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(captured) && clipPaths(list).contains(captured), 5000); QVERIFY(!QFile::exists(capture)); QCOMPARE(gameOf(captured), QString("Grand Theft Auto VI"));
        QVERIFY(shown(QStringLiteral("Un fichier classé rangé dans le dossier de son jeu")));
        QVERIFY(shown(QStringLiteral("Classer un clip le range maintenant aussi dans le dossier du jeu. Dossier : « Grand Theft Auto VI ».")));
        auto* classify = window.findChild<QPushButton*>("classify-clip"); auto* popup = window.findChild<LibraryPage*>("library-page")->findChild<ClassifyPopup*>();
        auto* game = popup->findChild<QLineEdit*>("classify-game"); auto* suggestions = popup->findChild<QListWidget*>();
        // A game whose folder was made by hand under another letter case: that folder takes the clip, the name chosen stays.
        list->selectPaths({alpha}); classify->click(); QVERIFY(!popup->isHidden()); QCOMPARE(popup->findChild<QLabel*>("classify-note")->text(), QStringLiteral("Le fichier va dans le dossier du jeu."));
        game->setText("Dead by Daylight"); QTest::keyClick(game, Qt::Key_Return);
        const auto filed = QDir(library).filePath("dead by daylight/Alpha.mp4");
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(filed) && clipPaths(list).contains(filed), 5000); QVERIFY(!QFile::exists(alpha)); QCOMPARE(gameOf(filed), QString("Dead by Daylight")); QCOMPARE(digest(filed), m_digest);
        QVERIFY(shown(QStringLiteral("Clip classé dans « Dead by Daylight »"))); QVERIFY(shown(QStringLiteral("Le fichier est dans le dossier « dead by daylight ».")));
        QTRY_COMPARE_WITH_TIMEOUT(list->selectedPaths(), QStringList{filed}, 3000);
        // Back to its folder of origin: where it was before, under the name of that folder.
        classify->click(); QVERIFY(!popup->isHidden()); suggestions->setCurrentRow(suggestions->count() - 1); QCOMPARE(suggestions->currentItem()->text(), QStringLiteral("Revenir au dossier d'origine")); QTest::keyClick(game, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(alpha) && clipPaths(list).contains(alpha), 5000); QVERIFY(!QFile::exists(filed)); QCOMPARE(gameOf(alpha), QString("Clips"));
        QVERIFY(shown(QStringLiteral("Clip rendu à son dossier d'origine"))); QVERIFY(shown(QStringLiteral("Le fichier est revenu dans « Clips ».")));
        // A clip the editor held lets go of it for the move, and the editor follows it to its new place.
        emit list->openRequested(bravo); auto* player = window.findChild<ClipPlayer*>(); QTRY_VERIFY_WITH_TIMEOUT(player->snapshot().loaded, 5000);
        window.setPage(MainWindow::Library); list->selectPaths({bravo}); classify->click(); game->setText("Grand Theft Auto VI"); QTest::keyClick(game, Qt::Key_Return);
        const auto followed = QDir(library).filePath("Grand Theft Auto VI/Bravo.mp4");
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(followed) && clipPaths(list).contains(followed), 5000); QVERIFY(!QFile::exists(bravo)); QCOMPARE(window.findChild<ClipEditor*>()->clipPath(), followed); QCOMPARE(digest(followed), m_digest);
        LibraryLabels labels(directory.filePath("config/library-tags.json")); QVERIFY(labels.load(error)); QCOMPARE(QDir::cleanPath(labels.originOf(followed)), QDir::cleanPath(QDir(library).filePath("Clips"))); QVERIFY(labels.originOf(alpha).isEmpty());
        window.close();
    }
    void libraryFavouritesRenameAndSortingFollowTheClip() {
        QTemporaryDir directory; const auto library = directory.filePath("clips"); QVERIFY(QDir().mkpath(QDir(library).filePath("Jeu test")));
        const auto alpha = QDir(library).filePath("Jeu test/Alpha.mp4"), bravo = QDir(library).filePath("Bravo.mp4"); QVERIFY(QFile::copy(m_source, alpha)); QVERIFY(QFile::copy(m_source, bravo));
        ConfigStore store(directory.filePath("config")); auto config = AppConfig::defaults(); config.libraryPath = library; QString error; QVERIFY(store.save(config, error));
        MainWindow window(directory.filePath("config")); window.setAttribute(Qt::WA_DontShowOnScreen); window.show();
        auto* list = window.findChild<ClipListView*>("clip-library"); auto* page = window.findChild<LibraryPage*>("library-page"); QTRY_COMPARE_WITH_TIMEOUT(clipPaths(list).size(), 2, 3000);
        const auto data = [&](const QString& path, int role) { return list->clips()->index(list->rowOf(path), 0).data(role); };
        QCOMPARE(data(alpha, ClipRole::Game).toString(), QString("Jeu test")); QVERIFY(!data(alpha, ClipRole::Favorite).toBool());
        // Under the default 20 Mo limit, a small clip is ready to drag as it is.
        QCOMPARE(data(alpha, ClipRole::FitText).toString(), QStringLiteral("Prêt pour Discord")); QVERIFY(data(alpha, ClipRole::FitOk).toBool());
        emit page->favoriteRequested({alpha}, true); QTRY_VERIFY_WITH_TIMEOUT(data(alpha, ClipRole::Favorite).toBool(), 3000); QVERIFY(!data(bravo, ClipRole::Favorite).toBool());
        page->setFilter(LibraryPage::Favorites); QCOMPARE(clipPaths(list), QStringList{alpha}); page->setFilter(LibraryPage::All); QCOMPARE(clipPaths(list).size(), 2);
        // Renaming keeps the folder, the extension, the content, and every mark of the clip.
        emit page->renameRequested(alpha, QStringLiteral("Clutch été 1v3")); const auto renamed = QDir(library).filePath(QStringLiteral("Jeu test/Clutch été 1v3.mp4"));
        QTRY_VERIFY_WITH_TIMEOUT(clipPaths(list).contains(renamed), 5000); QVERIFY(!QFile::exists(alpha)); QCOMPARE(digest(renamed), m_digest); QTRY_VERIFY_WITH_TIMEOUT(data(renamed, ClipRole::Favorite).toBool(), 3000);
        LibraryLabels labels(directory.filePath("config/library-tags.json")); QVERIFY(labels.load(error)); QVERIFY(labels.isFavorite(renamed)); QVERIFY(!labels.isFavorite(alpha));
        // A name already taken, or one that is no file name, changes nothing.
        emit page->renameRequested(bravo, QStringLiteral("a/b")); QTest::qWait(300); QVERIFY(QFile::exists(bravo));
        // Inline rename from the list: F2 opens a field on the name, Enter commits.
        page->rename(bravo); auto* field = list->findChild<QLineEdit*>("clip-rename"); QVERIFY(field); QCOMPARE(field->text(), QString("Bravo")); field->setText("Charlie"); QTest::keyClick(field, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(clipPaths(list).contains(QDir(library).filePath("Charlie.mp4")), 5000);
        window.close();
    }
    void theDiagnosticDescribesTheMachineAndSaysWhatToLookAtFirst() {
        if (QGuiApplication::platformName()!="offscreen") return runWithPrivateClipboard();
        QTemporaryDir directory; const auto library = directory.filePath("Clips"); QVERIFY(QDir().mkpath(library));
        ConfigStore store(directory.filePath("config")); auto config = AppConfig::defaults(); config.libraryPath = library;
        // A clip far bigger than any screen, taken from the first screen of the machine when it has one.
        const auto catalog = SourceCatalog::discover(); QString screen; for (const auto& target : catalog.videoTargets) if (screen.isEmpty() && target.id.startsWith("screen:")) screen = target.id;
        auto& video = config.profiles.first().video; video.targetId = screen; video.width = 3840; video.height = 2160;
        QString error; QVERIFY(store.save(config, error));
        MainWindow window(directory.filePath("config")); window.setAttribute(Qt::WA_DontShowOnScreen); window.show();
        MachineLoad load; load.processor = 97; load.memory = 40; load.graphics = 30; load.encoder = 0; int findings = 0;
        const auto text = window.diagnosticText(load, &findings);
        { QFile file(previewPath("diagnostic.txt")); QVERIFY(file.open(QIODevice::WriteOnly)); file.write(text.toUtf8()); }
        // The machine, the settings of Windows around a game, the screens and the load, before the profile and the journal.
        for (const auto& expected : {QStringLiteral(" · diagnostic du "), QStringLiteral("Processeur : "), QStringLiteral("Mémoire : "), QStringLiteral("Windows : planification de la carte graphique par le matériel (HAGS) "), QStringLiteral("mode Jeu "), QStringLiteral("enregistrement de la Game Bar "),
                                     QStringLiteral("Clipsapp : priorité "), QStringLiteral("Autres enregistreurs ouverts : "), QStringLiteral("Charge du PC à l'instant : processeur 97 %, mémoire 40 %, carte graphique 30 %, encodeur vidéo 0 %."), QStringLiteral("Disque des clips : "), QStringLiteral("À regarder en premier :"), QStringLiteral("Profil « "), QStringLiteral("Replay : arrêté")})
            QVERIFY2(text.contains(expected), qPrintable(expected + QStringLiteral(" absent de\n") + text));
        // What stands out is said in words, first: the processor given as saturated, and the clip bigger than its screen.
        QVERIFY2(findings >= 1 && text.contains(QStringLiteral("- Le processeur est à 97 % à l'instant")), qPrintable(text));
        QVERIFY(text.indexOf(QStringLiteral("À regarder en premier :")) < text.indexOf(QStringLiteral("Profil « ")));
        if (!screen.isEmpty()) {
            const auto captured = QRegularExpression(QStringLiteral("(\\d+) × (\\d+) à \\d+ Hz[^\\n]* · capturé")).match(text); QVERIFY2(captured.hasMatch(), qPrintable(text));
            if (captured.captured(1).toInt() < 3840 && captured.captured(2).toInt() < 2160) QVERIFY2(text.contains(QStringLiteral("- Le clip est enregistré en 3840 × 2160 alors que l'écran capturé fait %1 × %2").arg(captured.captured(1), captured.captured(2))), qPrintable(text));
        }
        // The name of the account never leaves with it.
        QVERIFY(!text.contains(QDir::homePath(), Qt::CaseInsensitive)); QVERIFY(!text.contains(QDir::toNativeSeparators(QDir::homePath()), Qt::CaseInsensitive));
        // The button measures the load for a second without holding the window, then copies the whole and says how many points come first.
        const auto before = QApplication::clipboard()->text(); window.findChild<QPushButton*>("copy-diagnostic")->click(); QCOMPARE(QApplication::clipboard()->text(), before);
        QTRY_VERIFY_WITH_TIMEOUT(QApplication::clipboard()->text().contains(QStringLiteral("À regarder en premier")), 6000); QVERIFY(QApplication::clipboard()->text().contains(QStringLiteral("Charge du PC à l'instant : processeur ")));
        const auto* said = window.findChild<QLabel*>("toast-title"); QVERIFY(said); QCOMPARE(said->text(), QStringLiteral("Diagnostic copié"));
        if (!screen.isEmpty()) QVERIFY2(window.findChild<QLabel*>("toast-text")->text().contains(QStringLiteral("à regarder y figure")), qPrintable(window.findChild<QLabel*>("toast-text")->text()));
        QApplication::clipboard()->setText(before);
    }
    void firstLaunchWelcomesThenSettingsPresetsOnlyFillExistingSettings() {
        QTemporaryDir directory; const auto configPath = directory.filePath("config"); QString error;
        {
            MainWindow window(configPath); window.setAttribute(Qt::WA_DontShowOnScreen); window.show();
            auto* welcome = window.findChild<QWidget*>("onboarding"); QVERIFY(welcome); QVERIFY(welcome->isVisible()); QVERIFY(!window.findChild<QWidget*>("sidebar")->isEnabled());
            // Nothing can start before the four choices are made, and the strip says why.
            QVERIFY(!window.findChild<QPushButton*>("replay-primary")->isEnabled()); QVERIFY(!window.findChild<QPushButton*>("onboarding-start")->isEnabled());
            window.findChild<QPushButton*>("onboarding-next-0")->click(); QVERIFY(window.grab().save(previewPath("onboarding.png")));
            // The quality is a step of its own, with the tiles of the settings: a size, a frequency, a preset.
            QPushButton* screen = nullptr; for (auto* tile : window.findChild<QWidget*>("onboarding")->findChildren<QPushButton*>()) if (!screen && tile->property("target").isValid()) screen = tile;
            // The main screen is proposed before any click: it is the one captured unless another is chosen.
            for (auto* tile : window.findChild<QWidget*>("onboarding")->findChildren<QPushButton*>()) if (tile->property("target").isValid()) QCOMPARE(tile->isChecked(), tile->property("targetLabel").toString().endsWith(QStringLiteral("principal")));
            if (screen) {
                screen->click(); window.findChild<QPushButton*>("onboarding-next-1")->click(); QVERIFY(window.findChild<QPushButton*>("onboarding-quality-1")->isChecked());
                window.findChild<QPushButton*>("onboarding-resolution-1440")->click(); window.findChild<QPushButton*>("onboarding-quality-2")->click(); QVERIFY(window.findChild<QPushButton*>("onboarding-quality-2")->isChecked());
                QTest::qWait(60); QCoreApplication::processEvents(); QVERIFY(window.grab().save(previewPath("onboarding-quality.png")));
                // Back to what the rest of this test expects of a first launch.
                window.findChild<QPushButton*>("onboarding-resolution-1080")->click(); window.findChild<QPushButton*>("onboarding-quality-1")->click();
            }
            QVERIFY(!QFile::exists(QDir(configPath).filePath("settings.json")));
            window.findChild<QPushButton*>("onboarding-skip")->click();
            QVERIFY(QFile::exists(QDir(configPath).filePath("settings.json"))); QVERIFY(!welcome->isVisible()); QVERIFY(window.findChild<QWidget*>("sidebar")->isEnabled());
            QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QLabel*>("library-summary")->text().startsWith(QStringLiteral("Aucun clip")), 3000); QTest::qWait(50);
            QVERIFY(window.findChild<QPushButton*>("empty-start-replay")->isVisible()); QVERIFY(window.grab().save(previewPath("library-empty.png"))); window.close();
        }
        MainWindow window(configPath); window.setAttribute(Qt::WA_DontShowOnScreen); window.show(); QVERIFY(!window.findChild<QWidget*>("onboarding")->isVisible());
        // The recording has its button beside the replay, and its own shortcut in the settings.
        auto* record = window.findChild<QCheckBox*>("record-switch"); QVERIFY(record); QVERIFY(record->isVisible()); QVERIFY(record->isEnabled()); QVERIFY(!record->isChecked());
        QCOMPARE(window.findChild<QKeySequenceEdit*>("record-hotkey")->keySequence(), QKeySequence::fromString("Ctrl+Alt+F9", QKeySequence::PortableText));
        window.setPage(MainWindow::Settings); auto* fps = window.findChild<Segmented*>("fps"); auto* saveBar = window.findChild<QWidget*>("savebar"); QVERIFY(fps); QVERIFY(saveBar);
        const auto chosen = [&](const char* name) { return window.findChild<QPushButton*>(name)->isChecked(); }; const auto press = [&](const char* name) { window.findChild<QPushButton*>(name)->click(); };
        QCOMPARE(fps->currentIndex(), 1); QVERIFY(saveBar->isHidden()); QVERIFY(chosen("quality-1")); QVERIFY(chosen("resolution-1080")); QVERIFY(!window.findChild<QWidget*>("advanced-toggle")->property("checked").toBool());
        // A preset is a word, whatever the size: light in 1440p gives its own bitrate, and the tiles say what each gives.
        press("resolution-1440"); press("quality-0"); QVERIFY(chosen("quality-0")); QVERIFY(!chosen("quality-1")); QVERIFY(chosen("resolution-1440")); QVERIFY(!chosen("resolution-1080"));
        QCOMPARE(window.findChild<QSpinBox*>("bitrate")->value(), presetBitrate("light", 2560, 1440, 60, "h264")); QCOMPARE(fps->currentIndex(), 1);
        QVERIFY2(window.findChild<QLabel*>("quality-weight")->text().contains(QStringLiteral("Un clip de 60 s")), qPrintable(window.findChild<QLabel*>("quality-weight")->text()));
        // At 144 FPS the preset follows: more images, more data.
        fps->setCurrentIndex(3); QCOMPARE(window.findChild<QSpinBox*>("bitrate")->value(), presetBitrate("light", 2560, 1440, 144, "h264")); QVERIFY(chosen("quality-0")); fps->setCurrentIndex(1);
        QVERIFY(!saveBar->isHidden()); QCOMPARE(window.findChild<QLabel*>("settings-dirty")->text(), QStringLiteral("2 modifications non enregistrées")); QVERIFY(window.isWindowModified());
        // Ten minutes at this bitrate do not fit under the default ceiling: the estimate says so.
        window.findChild<QSpinBox*>("replay-duration")->setValue(600); QVERIFY(!window.findChild<QWidget*>("memory-warning")->isHidden());
        QVERIFY(window.grab().save(previewPath("settings-capture.png")));
        window.findChild<QPushButton*>("settings-tab-1")->click(); QVERIFY(window.findChild<QWidget*>("audio-lane-0"));
        // Each track has its usual level in the clips; it is a setting like the others, saved or given back with them.
        auto* usual = window.findChild<QSlider*>("track-mix-0"); QVERIFY(usual); QCOMPARE(usual->value(), 100); QVERIFY(!usual->toolTip().isEmpty()); usual->setValue(70);
        QCOMPARE(window.findChild<QLabel*>("settings-dirty")->text(), QStringLiteral("4 modifications non enregistrées"));
        QTest::qWait(50); QVERIFY(window.grab().save(previewPath("settings-audio.png")));
        window.findChild<QPushButton*>("settings-tab-2")->click(); QVERIFY(window.grab().save(previewPath("settings-general.png")));
        // "Annuler" gives the saved settings back; nothing was written meanwhile.
        window.findChild<QPushButton*>("settings-revert")->click(); QCOMPARE(fps->currentIndex(), 1); QVERIFY(chosen("quality-1")); QVERIFY(chosen("resolution-1080")); QVERIFY(saveBar->isHidden()); QVERIFY(!window.isWindowModified());
        // The lanes are drawn again with the settings given back; the ones they replace go with the next event.
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QCOMPARE(window.findChild<QSlider*>("track-mix-0")->value(), 100);
        AppConfig stored; QVERIFY(ConfigStore(configPath).load(stored, error)); QCOMPARE(stored.activeProfile()->video.fps, 60); QVERIFY(stored.defaultMix.isEmpty());
        window.findChild<QSlider*>("track-mix-0")->setValue(70); window.findChild<QSlider*>("track-mix-2")->setValue(130); window.findChild<QPushButton*>("settings-save")->click();
        QVERIFY(ConfigStore(configPath).load(stored, error)); QCOMPARE(stored.defaultMix, (TrackMix{{mixKey("Micro"), 0.7}, {mixKey("Discord"), 1.3}}));
        window.findChild<QSlider*>("track-mix-0")->setValue(100); window.findChild<QSlider*>("track-mix-2")->setValue(100); window.findChild<QPushButton*>("settings-save")->click();
        QVERIFY(ConfigStore(configPath).load(stored, error)); QVERIFY(stored.defaultMix.isEmpty());
        press("resolution-1440"); press("quality-2"); window.findChild<QPushButton*>("settings-save")->click(); QVERIFY(saveBar->isHidden());
        QVERIFY(ConfigStore(configPath).load(stored, error)); QCOMPARE(stored.activeProfile()->video.height, 1440); QCOMPARE(stored.activeProfile()->video.bitrateMbps, 55); QCOMPARE(stored.activeProfile()->video.preset, QString("high"));
        // Set by hand in the advanced settings: the presets let go, the level appears, the bitrate turns into a ceiling and the estimate into a maximum.
        auto* mode = window.findChild<QComboBox*>("rate-control"); auto* level = window.findChild<QComboBox*>("quality-level"); QVERIFY(mode); QVERIFY(level); QVERIFY(level->isHidden());
        QCOMPARE(stored.activeProfile()->video.rateControl, QString("bitrate")); QVERIFY(window.findChild<QWidget*>("memory-warning")->isHidden());
        press("settings-tab-0"); QVERIFY(!mode->isVisible()); window.findChild<QCheckBox*>("advanced-toggle")->click(); QVERIFY(mode->isVisible());
        mode->setCurrentIndex(mode->findData("quality")); level->setCurrentIndex(level->findData(14)); window.findChild<QSpinBox*>("bitrate")->setValue(200);
        for (const char* name : {"quality-0", "quality-1", "quality-2"}) QVERIFY(!chosen(name)); QVERIFY(window.findChild<QLabel*>("quality-summary")->text().startsWith(QStringLiteral("Personnalisé")));
        QCOMPARE(mode->currentData().toString(), QString("quality")); QVERIFY(!level->isHidden()); QVERIFY(!window.findChild<QWidget*>("memory-warning")->isHidden());
        for (const auto& name : {"rate-control", "quality-level", "effort", "bitrate", "fps"}) QVERIFY(!window.findChild<QWidget*>(name)->toolTip().isEmpty());
        window.findChild<QPushButton*>("settings-tab-0")->click(); QTest::qWait(50);
        for (auto* area : window.findChildren<QAbstractScrollArea*>()) if (area->isVisible() && area->findChild<QWidget*>("effort")) area->verticalScrollBar()->setValue(area->verticalScrollBar()->maximum());
        QTest::qWait(50); QVERIFY(window.grab().save(previewPath("settings-quality.png")));
        // The estimate is a range that follows the level, with what the ceiling allows at most.
        auto* memory = window.findChild<QComboBox*>("replay-memory"); memory->setCurrentIndex(memory->findData(2048)); QVERIFY(window.findChild<QWidget*>("memory-warning")->isHidden());
        auto* estimate = window.findChild<QLabel*>("memory-estimate"); const auto nearLossless = estimate->text(); QVERIFY2(nearLossless.contains(QStringLiteral(" à ")) && nearLossless.contains(QStringLiteral("433 au plus")), qPrintable(nearLossless));
        level->setCurrentIndex(level->findData(20)); QVERIFY(estimate->text() != nearLossless); QVERIFY(estimate->text().contains(QStringLiteral("433 au plus")));
        QTest::qWait(50); QVERIFY(window.grab().save(previewPath("settings-quality-range.png"))); level->setCurrentIndex(level->findData(14));
        window.findChild<QComboBox*>("effort")->setCurrentIndex(1); window.findChild<QPushButton*>("settings-save")->click();
        QVERIFY(ConfigStore(configPath).load(stored, error)); QCOMPARE(stored.activeProfile()->video.rateControl, QString("quality")); QCOMPARE(stored.activeProfile()->video.quality, 14);
        QCOMPARE(stored.activeProfile()->video.bitrateMbps, 200); QCOMPARE(stored.activeProfile()->video.effort, QString("thorough")); QVERIFY(stored.activeProfile()->video.preset.isEmpty());
        // A preset chosen again gives its own settings back: a target bitrate, the level leaves the page.
        press("quality-2"); QVERIFY(chosen("quality-2")); QCOMPARE(mode->currentData().toString(), QString("bitrate")); QCOMPARE(window.findChild<QSpinBox*>("bitrate")->value(), 55); QVERIFY(level->isHidden());
        // Ten minutes at 300 Mbit/s weigh on the memory of a PC: past a share of it, the disk is proposed, and can be declined.
        window.findChild<QSpinBox*>("replay-duration")->setValue(600); window.findChild<QSpinBox*>("bitrate")->setValue(300);
        auto expected = AppConfig::defaults().profiles.first(); expected.video.width = 2560; expected.video.height = 1440; expected.video.bitrateMbps = 300; expected.replay.durationSeconds = 600;
        auto* proposal = window.findChild<QWidget*>("disk-proposal"); QVERIFY(proposal); QCOMPARE(proposal->isVisible(), suggestsDiskBuffer(expected, physicalMemoryBytes()));
        if (proposal->isVisible()) {
            for (auto* area : window.findChildren<QScrollArea*>()) if (area->isVisible() && area->widget()->isAncestorOf(proposal)) area->ensureWidgetVisible(proposal);
            QTest::qWait(50); QVERIFY(window.grab().save(previewPath("settings-disk-proposal.png")));
            window.findChild<QPushButton*>("keep-memory-buffer")->click(); QVERIFY(!proposal->isVisible());
        }
        window.findChild<QSpinBox*>("bitrate")->setValue(50);
        // On the disk, the buffer has its own ceiling and folder, beside Clipsapp unless another is chosen; the memory ceiling leaves.
        auto* storage = window.findChild<QComboBox*>("replay-storage"); auto* diskBox = window.findChild<QWidget*>("disk-buffer"); QVERIFY(storage); QVERIFY(diskBox);
        QVERIFY(!diskBox->isVisible()); QVERIFY(memory->isVisible());
        storage->setCurrentIndex(storage->findData("disk")); QVERIFY(diskBox->isVisible()); QVERIFY(!memory->isVisible()); QVERIFY(!proposal->isVisible());
        QVERIFY(window.findChild<QLineEdit*>("replay-disk-folder")->placeholderText().endsWith(QStringLiteral("Buffer du replay")));
        QVERIFY2(window.findChild<QLabel*>("disk-space")->text().contains(QStringLiteral("libres")), qPrintable(window.findChild<QLabel*>("disk-space")->text()));
        QVERIFY2(estimate->text().startsWith(QStringLiteral("Espace estimé sur le disque")), qPrintable(estimate->text()));
        for (auto* area : window.findChildren<QScrollArea*>()) if (area->isVisible() && area->widget()->isAncestorOf(diskBox)) area->ensureWidgetVisible(diskBox);
        QTest::qWait(50); QVERIFY(window.grab().save(previewPath("settings-disk.png")));
        window.findChild<QPushButton*>("settings-revert")->click(); QVERIFY(saveBar->isHidden()); window.close();
    }
    void eachThemeColorsTheWholeWindowWhileItIsOpen() {
        QTemporaryDir directory; const auto library = directory.filePath("clips");
        for (const auto& game : {QStringLiteral("ARC Raiders"), QStringLiteral("FC 27")}) { QVERIFY(QDir().mkpath(library + '/' + game)); for (int index = 0; index < 3; ++index) QVERIFY(QFile::copy(m_source, QStringLiteral("%1/%2/%2-clip-%3.mp4").arg(library, game).arg(index))); }
        { auto config = AppConfig::defaults(); config.libraryPath = library; QString error; QVERIFY(ConfigStore(directory.filePath("config")).save(config, error)); }
        MainWindow window(directory.filePath("config")); window.setAttribute(Qt::WA_DontShowOnScreen); window.show();
        auto* list = window.findChild<ClipListView*>("clip-library"); QTRY_COMPARE_WITH_TIMEOUT(clipPaths(list).size(), 6, 8000); QTest::qWait(400);
        ReplayView view; view.state = ReplayView::Running; view.seconds = 60; view.capacity = 60; view.bytes = 27 << 20; view.canSave = true; view.hotkey = "Alt+F10"; view.recordHotkey = "Ctrl+Alt+F9"; view.liveSummary = QStringLiteral("ARC Raiders détecté · 1440p 60 FPS · h264_nvenc");
        for (const auto& preset : themePresets()) {
            applyColors(preset.colors); window.findChild<ReplayStrip*>()->apply(view);
            window.setPage(MainWindow::Library); QTest::qWait(150); QVERIFY(window.grab().save(previewPath(QStringLiteral("theme-%1-library.png").arg(preset.id))));
            window.setPage(MainWindow::Settings); QTest::qWait(150); QVERIFY(window.grab().save(previewPath(QStringLiteral("theme-%1-settings.png").arg(preset.id))));
        }
        applyColors(ThemeColors{}); window.close();
        // The thumbnails and analyses of its clips end here, rather than during the next test.
        QThreadPool::globalInstance()->waitForDone(15000);
    }
    void aThemeIsChosenTriedSharedAndKept() {
        if (QGuiApplication::platformName()!="offscreen") return runWithPrivateClipboard();
        QTemporaryDir directory; const auto configPath = directory.filePath("config");
        { auto config = AppConfig::defaults(); config.libraryPath = directory.filePath("clips"); QString error; QVERIFY(ConfigStore(configPath).save(config, error)); }
        MainWindow window(configPath); window.setAttribute(Qt::WA_DontShowOnScreen); window.show(); QCOMPARE(tk::accent, ThemeColors{}.accent);
        window.setPage(MainWindow::Settings); window.findChild<QPushButton*>("settings-tab-2")->click();
        const auto violet = themePresets().at(1); QCOMPARE(violet.id, QStringLiteral("violet"));
        // A theme picked shows at once in the whole window, as a change to save.
        window.findChild<QPushButton*>("theme-preset-violet")->click(); QCOMPARE(tk::accent, violet.colors.accent); QVERIFY(tk::windowGradient);
        QVERIFY(window.findChild<QPushButton*>("theme-preset-violet")->isChecked()); QVERIFY(window.findChild<QLabel*>("settings-dirty")->isVisible());
        for (auto* area : window.findChildren<QScrollArea*>()) if (area->isVisible() && area->widget()->isAncestorOf(window.findChild<QWidget*>("theme-editor"))) area->ensureWidgetVisible(window.findChild<QWidget*>("theme-editor"), 0, 0);
        QTest::qWait(100); QVERIFY(window.grab().save(previewPath("settings-appearance-violet.png")));
        // In the picker, each color tried is the theme's at once; cancelled, the one before comes back.
        bool tried = false;
        QTimer::singleShot(300, &window, [&] {
            auto* picker = window.findChild<QDialog*>("color-picker"); if (!picker) return;
            auto* code = picker->findChild<QLineEdit*>("color-code"); code->selectAll(); QTest::keyClicks(code, QStringLiteral("#FF5A36"));
            tried = tk::accent == QColor(0xFF, 0x5A, 0x36); QTest::qWait(50); picker->grab().save(previewPath("theme-color-picker.png")); window.grab().save(previewPath("theme-color-trying.png")); picker->reject();
        });
        window.findChild<QPushButton*>("theme-accent")->click(); QVERIFY(tried); QCOMPARE(tk::accent, violet.colors.accent);
        // Copied, it is one line; given back, the default theme returns; pasted, even inside a message, it comes back whole.
        window.findChild<QPushButton*>("theme-copy")->click(); const auto code = QApplication::clipboard()->text(); QVERIFY(code.startsWith(QStringLiteral("clipsapp-theme-")));
        window.findChild<QPushButton*>("theme-reset")->click(); QCOMPARE(tk::accent, ThemeColors{}.accent);
        QApplication::clipboard()->setText(QStringLiteral("Essaie mon thème : %1 !").arg(code)); window.findChild<QPushButton*>("theme-paste")->click(); QCOMPARE(tk::accent, violet.colors.accent);
        QApplication::clipboard()->setText(QStringLiteral("rien")); window.findChild<QPushButton*>("theme-paste")->click(); QCOMPARE(tk::accent, violet.colors.accent);
        // Saved, it is in the settings, and its icon is written for the Start menu.
        window.findChild<QPushButton*>("settings-save")->click();
        AppConfig stored; QString error; QVERIFY(ConfigStore(configPath).load(stored, error)); QCOMPARE(themeFromSettings(stored.theme), violet.colors);
        const auto icons = QDir(configPath).entryList({QStringLiteral("Clipsapp-*.ico")}, QDir::Files); QCOMPARE(icons.size(), 1);
        QVERIFY(QIcon(QDir(configPath).filePath(icons.first())).availableSizes().contains(QSize(256, 256)));
        // Tried and given back, the saved theme returns.
        window.findChild<QPushButton*>("theme-preset-night")->click(); QCOMPARE(tk::accent, themePresets().at(2).colors.accent);
        window.findChild<QPushButton*>("settings-revert")->click(); QCOMPARE(tk::accent, violet.colors.accent);
        // Back to the default theme, the program's own icon serves again.
        window.findChild<QPushButton*>("theme-reset")->click(); window.findChild<QPushButton*>("settings-save")->click();
        QVERIFY(QDir(configPath).entryList({QStringLiteral("Clipsapp-*.ico")}, QDir::Files).isEmpty()); QCOMPARE(tk::accent, ThemeColors{}.accent);
        window.close(); QThreadPool::globalInstance()->waitForDone(15000);
    }
    void duringACaptureOnlyWhatItUsesWaits() {
        QTemporaryDir directory; const auto configPath = directory.filePath("config");
        { auto config = AppConfig::defaults(); config.libraryPath = directory.filePath("clips"); QString error; QVERIFY(ConfigStore(configPath).save(config, error)); }
        MainWindow window(configPath); window.setAttribute(Qt::WA_DontShowOnScreen); window.show(); window.setPage(MainWindow::Settings);
        auto* settings = window.findChild<SettingsPage*>(); QVERIFY(settings); settings->setLocked(true);
        // The audio rows are drawn again; those they replace go with the next event.
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        const auto enabled = [&window](const char* name) { auto* widget = window.findChild<QWidget*>(name); return widget && widget->isEnabled(); };
        // What the capture uses waits: what is captured, its quality, the replay's buffer, the sources, the profile.
        for (const char* name : {"video-target", "quality-0", "replay-duration", "replay-storage", "replay-memory", "add-source", "source-edit-0"}) QVERIFY2(!enabled(name), name);
        QVERIFY(!window.findChild<QComboBox*>("profile-choice") || !window.findChild<QComboBox*>("profile-choice")->isEnabled());
        // The rest applies at once: shortcuts, folder, usual volumes, themes and the whole General tab.
        for (const char* name : {"record-hotkey-change", "screenshot-hotkey-change", "libraryPath", "track-mix-0", "theme-preset-violet", "clip-saved-sound", "settings-tab-0", "settings-tab-1", "settings-tab-2"}) QVERIFY2(enabled(name), name);
        QVERIFY(window.findChild<QWidget*>("settings-locked")->isVisible());
        window.findChild<QPushButton*>("settings-tab-0")->click(); QTest::qWait(100); QVERIFY(window.grab().save(previewPath("settings-locked-capture.png")));
        window.findChild<QPushButton*>("settings-tab-1")->click(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QTest::qWait(100); QVERIFY(window.grab().save(previewPath("settings-locked-audio.png")));
        // Changed and saved during the capture, without stopping it.
        window.findChild<QPushButton*>("settings-tab-2")->click(); window.findChild<QPushButton*>("theme-preset-violet")->click();
        QVERIFY(window.findChild<QWidget*>("savebar")->isVisible()); window.findChild<QPushButton*>("settings-save")->click();
        AppConfig stored; QString error; QVERIFY(ConfigStore(configPath).load(stored, error)); QCOMPARE(themeFromSettings(stored.theme), themePresets().at(1).colors);
        settings->setLocked(false); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); for (const char* name : {"video-target", "replay-duration", "add-source", "source-edit-0"}) QVERIFY2(enabled(name), name);
        window.findChild<QPushButton*>("theme-reset")->click(); window.findChild<QPushButton*>("settings-save")->click(); window.close();
    }
    void aThemeTravelsAsOneLineAndStaysDark() {
        auto colors = themePresets().at(1).colors; ThemeColors read;
        QVERIFY(readThemeCode(themeCode(colors), read)); QCOMPARE(read, colors);
        QVERIFY(readThemeCode(QStringLiteral("> CLIPSAPP-THEME-0f0b17-a98bff-eeeaf7-0-0-90"), read)); QVERIFY(!read.windowGradient); QVERIFY(!read.accentGradient); QCOMPARE(read.angle, 90);
        QVERIFY(!readThemeCode(QStringLiteral("clipsapp-theme-zzzzzz"), read));
        // A light background is darkened, a dark text lightened: the themes stay dark for now.
        colors.background = QColor(Qt::white); colors.text = QColor(Qt::black); const auto dark = darkTheme(colors);
        QVERIFY(dark.background.lightnessF() <= 0.221); QVERIFY(dark.text.lightnessF() >= 0.719);
        QCOMPARE(themeFromSettings(themeSettings(ThemeColors{})), ThemeColors{}); QVERIFY(themeSettings(ThemeColors{}).background.isEmpty());
    }
    void theStripShowsTheReplayAndTheRecordingEachInItsTile() {
        ReplayStrip strip; strip.resize(1314, 60); strip.setAttribute(Qt::WA_DontShowOnScreen); strip.show();
        auto* replayBox = strip.findChild<QWidget*>("replay-status"); auto* recordBox = strip.findChild<QWidget*>("record-status");
        auto* replaySwitch = strip.findChild<QCheckBox*>("replay-switch"); auto* recordSwitch = strip.findChild<QCheckBox*>("record-switch"); auto* primary = strip.findChild<QPushButton*>("replay-primary");
        QVERIFY(replayBox && recordBox && replaySwitch && recordSwitch && primary); QVERIFY(!strip.findChild<QWidget*>("record-toggle")); QVERIFY(!strip.findChild<QWidget*>("replay-secondary"));
        ReplayView view; view.hotkey = "Alt+F10"; view.recordHotkey = "Ctrl+Alt+F9"; view.capacity = 60; view.liveSummary = QStringLiteral("1440p 60 FPS · h264_nvenc"); view.profileSummary = QStringLiteral("Profil Principal · Écran 1");
        const auto shot = [&](const QString& name) { QApplication::processEvents(); QVERIFY(strip.grab().save(previewPath(name))); };
        // Nothing runs: both tiles say so, their switches off; there is nothing to save yet.
        strip.apply(view); QVERIFY(replayBox->isVisible()); QVERIFY(recordBox->isVisible()); QVERIFY(!replaySwitch->isChecked()); QVERIFY(!recordSwitch->isChecked()); QVERIFY(replaySwitch->isEnabled());
        QVERIFY(primary->text().isEmpty());QCOMPARE(primary->parentWidget(),replayBox);QCOMPARE(primary->accessibleName(),QStringLiteral("Sauvegarder le clip")); QVERIFY(!primary->isEnabled()); shot("strip-idle.png");
        // The replay alone: its switch on, the clip can be saved.
        view.state = ReplayView::Running; view.seconds = 60; view.bytes = 27 << 20; view.canSave = true; strip.apply(view);
        QVERIFY(replaySwitch->isChecked()); QVERIFY(!recordSwitch->isChecked()); QVERIFY(primary->isEnabled()); shot("strip-replay.png");
        // The recording alone: its switch on, nothing to save from a replay that does not run.
        view.replay = false; view.recording = true; view.recordingSeconds = 79; view.recordingBytes = 31 << 20; view.seconds = 0; view.canSave = false; strip.apply(view);
        QVERIFY(!replaySwitch->isChecked()); QVERIFY(recordSwitch->isChecked()); QVERIFY(!primary->isEnabled()); shot("strip-recording.png");
        // Both: two tiles side by side, each with its switch on.
        view.replay = true; view.seconds = 60; view.canSave = true; strip.apply(view); QVERIFY(replaySwitch->isChecked()); QVERIFY(recordSwitch->isChecked()); QVERIFY(primary->isEnabled());
        // At any width, refreshed again and again as the replay does twice a second, it keeps one look,
        // and that look fits: it never hesitates between the full one and the compact one.
        for (const auto& shown : {std::pair{true, false}, std::pair{true, true}}) {
            auto steady = view; steady.replay = shown.first; steady.recording = shown.second; steady.seconds = 60; steady.bytes = 220 << 20; steady.liveSummary = QStringLiteral("EA SPORTS FC™ 27 détecté · 1440p 60 FPS · h264_nvenc");
            for (int width = 894; width <= 1314; width += 20) {
                strip.apply(steady); QApplication::processEvents(); strip.resize(width, 60); QApplication::processEvents();
                const auto first = primary->text(); strip.apply(steady); QApplication::processEvents(); strip.apply(steady); QApplication::processEvents();
                QVERIFY2(primary->text() == first, qPrintable(QStringLiteral("%1 px : %2 puis %3").arg(width).arg(first, primary->text())));
                for (auto* layout : strip.findChildren<QLayout*>()) layout->invalidate(); strip.layout()->invalidate();
                QVERIFY2(strip.layout()->minimumSize().width() <= width, qPrintable(QStringLiteral("%1 px, replay %2, enregistrement %3 : %4 nécessaires").arg(width).arg(shown.first).arg(shown.second).arg(strip.layout()->minimumSize().width())));
            }
        }
        // Both fit beside the side bar, at the usual width of the window and at its narrowest.
        for (const int width : {1220 - 86, 980 - 86}) {
            strip.resize(width, 60); QApplication::processEvents(); strip.apply(view); QApplication::processEvents(); strip.resize(width, 60); QApplication::processEvents();
            QVERIFY2(strip.layout()->minimumSize().width() <= width, qPrintable(QStringLiteral("%1 > %2").arg(strip.layout()->minimumSize().width()).arg(width)));
            QCOMPARE(strip.width(), width); shot(QStringLiteral("strip-both-%1.png").arg(width));
        }
    }
    void closingTheWindowLeavesTheApplicationBehindItsIconUntilQuit() {
        QTemporaryDir directory; const auto configPath = directory.filePath("config"); QString error;
        // The first time, a real Windows notification says where the window went: here it has been said.
        { auto config = AppConfig::defaults(); config.trayNoticeShown = true; QVERIFY2(ConfigStore(configPath).save(config, error), qPrintable(error)); }
        MainWindow window(configPath); window.setAttribute(Qt::WA_DontShowOnScreen); window.show();
        auto* tray = window.findChild<QSystemTrayIcon*>(); QVERIFY(tray); auto* menu = window.findChild<QMenu*>("tray-menu"); QVERIFY(menu);
        if (!QSystemTrayIcon::isSystemTrayAvailable()) QSKIP("No notification area on this system.");
        // A window that was never on screen has no icon to hide behind. The test keeps it off screen
        // and only lifts the mark, so that the icon comes with the next refresh of the settings.
        QVERIFY(!tray->isVisible()); window.setAttribute(Qt::WA_DontShowOnScreen, false);
        window.setPage(MainWindow::Settings); window.findChild<QPushButton*>("settings-tab-2")->click();
        auto* sound = window.findChild<QCheckBox*>("clip-saved-sound"); sound->setChecked(!sound->isChecked()); window.findChild<QPushButton*>("settings-save")->click(); QVERIFY(tray->isVisible());
        QStringList entries; for (const auto* action : menu->actions()) if (!action->isSeparator()) entries.append(action->text());
        QCOMPARE(entries, QStringList({QStringLiteral("Ouvrir Clipsapp"), QStringLiteral("Sauvegarder le clip"), QStringLiteral("Capturer une zone"), QStringLiteral("Prendre un screenshot"), QStringLiteral("Démarrer un enregistrement"), QStringLiteral("Démarrer le replay"), QStringLiteral("Quitter Clipsapp")}));
        QVERIFY(!menu->actions().at(2)->isEnabled());
        // Closing hides the window and ends nothing; unsaved settings are not asked about, they are still there.
        auto* replay = window.findChild<ReplayEngine*>(); QVERIFY(replay);
        QCOMPARE(replay->windowMode(), CaptureWindow::Visible);
        window.setAttribute(Qt::WA_DontShowOnScreen);
        window.showMinimized(); QTRY_COMPARE(replay->windowMode(), CaptureWindow::Minimized);
        window.showNormal(); QTRY_COMPARE(replay->windowMode(), CaptureWindow::Visible);
        window.setAttribute(Qt::WA_DontShowOnScreen, false);
        sound->setChecked(!sound->isChecked()); QVERIFY(!window.close()); QVERIFY(window.isHidden()); QVERIFY(tray->isVisible());
        QCOMPARE(replay->windowMode(), CaptureWindow::Tray);
        window.setAttribute(Qt::WA_DontShowOnScreen); emit tray->activated(QSystemTrayIcon::Context); QVERIFY(window.isHidden());
        emit tray->activated(QSystemTrayIcon::Trigger); QVERIFY(window.isVisible()); QVERIFY(!window.findChild<QWidget*>("savebar")->isHidden());
        QCOMPARE(replay->windowMode(), CaptureWindow::Visible);
        window.findChild<QPushButton*>("settings-revert")->click(); window.setAttribute(Qt::WA_DontShowOnScreen, false);
        QVERIFY(!window.close()); QVERIFY(window.isHidden());
        // "Quitter", in the menu of the icon, is what ends the application: the icon leaves with it.
        menu->actions().last()->trigger(); QVERIFY(!tray->isVisible());
        // With the setting off, the window closes as any other.
        window.setAttribute(Qt::WA_DontShowOnScreen); window.show(); window.setAttribute(Qt::WA_DontShowOnScreen, false);
        auto* keep = window.findChild<QCheckBox*>("close-to-tray"); QVERIFY(keep->isChecked()); keep->setChecked(false); window.findChild<QPushButton*>("settings-save")->click();
        QVERIFY(window.close()); QVERIFY(!tray->isVisible());
        AppConfig stored; QVERIFY(ConfigStore(configPath).load(stored, error)); QVERIFY(!stored.closeToTray);
    }
    void presentationImagesAreTheCroppedResultAtTheSizeOfTheScreen() {
        // The reader hands out the region asked for, fitted to the box: no pixel is rescaled when it is drawn.
        ClipReader whole(m_source, false), region(m_source, false), fitted(m_source, false);
        QVERIFY(!whole.setFrameOutput({})); QCOMPARE(whole.frameSize(), m_info.size);
        FrameOutput output; output.fit = true; output.box = {160, 96}; output.crop = {80, 48, 160, 96}; QVERIFY(region.setFrameOutput(output)); QVERIFY(!region.setFrameOutput(output)); QCOMPARE(region.frameSize(), QSize(160, 96));
        output.box = {1280, 720}; output.crop = {}; QVERIFY(fitted.setFrameOutput(output)); QCOMPARE(fitted.frameSize(), QSize(1200, 720));
        for (auto* reader : {&whole, &region, &fitted}) { reader->seek(1000); reader->readUntil(1001, m_stop, true); }
        const auto full = whole.frameAt(1000), part = region.frameAt(1000), large = fitted.frameAt(1000);
        QCOMPARE(full.size(), m_info.size); QCOMPARE(part.size(), QSize(160, 96)); QCOMPARE(large.size(), QSize(1200, 720)); QCOMPARE(part.format(), QImage::Format_RGB32);
        // Same frame, same pixels: the cropped image is the region of the whole one. Chroma is shared by 2 x 2 pixels, hence the tolerance.
        int worst = 0; const auto cut = full.copy(80, 48, 160, 96);
        for (int y = 4; y < 92; y += 3) for (int x = 4; x < 156; x += 3) { const QColor a = cut.pixelColor(x, y), b = part.pixelColor(x, y); worst = std::max({worst, qAbs(a.red() - b.red()), qAbs(a.green() - b.green()), qAbs(a.blue() - b.blue())}); }
        QVERIFY2(worst <= 12, qPrintable(QString::number(worst)));
        // The player in presentation plays the edit's crop at the box size, and keeps the light 720p preview otherwise.
        ClipPlayer player(nullptr, false); player.setPresentation({640, 384}); player.load(m_source); QTRY_VERIFY_WITH_TIMEOUT(player.snapshot().loaded && !player.snapshot().loading, 5000);
        QCOMPARE(player.snapshot().image.size(), QSize(640, 384));
        auto edit = defaultEdit(m_info); edit.crop = {80, 48, 96, 96}; player.setEdit(edit); QTRY_COMPARE_WITH_TIMEOUT(player.snapshot().image.size(), QSize(384, 384), 5000);
        player.setPlaying(true); QTRY_VERIFY_WITH_TIMEOUT(player.snapshot().positionMs > 300, 3000); QCOMPARE(player.snapshot().image.size(), QSize(384, 384)); player.close();
        ClipPlayer preview(nullptr, false); preview.load(m_source); QTRY_VERIFY_WITH_TIMEOUT(preview.snapshot().loaded && !preview.snapshot().loading, 5000); QCOMPARE(preview.snapshot().image.size(), m_info.size); preview.close();
        QCOMPARE(digest(m_source), m_digest);
    }
    void theFullScreenViewerHidesTheEditorsImageUntilItLeaves() {
        // A real window, out of sight: the editor's image is then shown by the graphics card, in a window
        // of its own that Windows draws above anything placed over it, the viewer included.
        QWidget window; window.setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus); window.setAttribute(Qt::WA_ShowWithoutActivating);
        auto* layout = new QVBoxLayout(&window); auto* editor = new ClipEditor; layout->addWidget(editor);
        window.resize(1000, 640); window.move(-6000, -6000); window.show(); editor->openClip(m_source);
        auto* canvas = editor->findChild<VideoCanvas*>(); QTRY_VERIFY_WITH_TIMEOUT(editor->ready(), 5000);
        if (!canvas->surface()) QSKIP("No direct display by the graphics card on this machine.");
        if (auto* play = editor->findChild<QPushButton*>("play-pause")) play->click();
        QTRY_VERIFY_WITH_TIMEOUT(canvas->surface()->isVisible(), 5000); editor->pausePlayback();
        const HWND image = HWND(canvas->surface()->winId());
        ClipViewer viewer(&window); viewer.setProperty("windowed", true); viewer.setVolume(0); viewer.open({m_source}, 0);
        QVERIFY(viewer.isVisible()); QVERIFY(!canvas->surface()->isVisible()); QVERIFY(!IsWindowVisible(image));
        // The editor asking for its image meanwhile, as when the window changes size, does not bring it back.
        canvas->surface()->show(); window.resize(1100, 700); QTest::qWait(300); QVERIFY(!IsWindowVisible(image));
        // The viewer's own image is not concerned.
        if (auto* own = viewer.findChild<VideoSurface*>()) { QTRY_VERIFY_WITH_TIMEOUT(own->isVisible(), 5000); }
        viewer.finish(); QVERIFY(canvas->surface()->isVisible()); QVERIFY(IsWindowVisible(image));
    }
    void viewersInsideTheWindowTakeTheKeysAndClicksWindowsSends() {
        // As on screen: the viewer has a window of its own inside the main one, and the keys and clicks
        // come through the window, as Windows sends them, not straight to the widget.
        QWidget window; window.setAttribute(Qt::WA_DontShowOnScreen); window.resize(800, 480); window.show();
        ClipViewer viewer(&window); viewer.setAttribute(Qt::WA_NativeWindow); QSignalSpy closed(&viewer, &ClipViewer::closed);
        auto* player = viewer.findChild<ClipPlayer*>(); viewer.open({m_source}, 0); QVERIFY(viewer.isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(player->snapshot().playing, 5000);
        // Nothing modal: a modal window inside the main one would block the main one, and itself with it.
        QCOMPARE(QGuiApplication::modalWindow(), nullptr);
        QTest::keyClick(window.windowHandle(), Qt::Key_Space); QTRY_VERIFY_WITH_TIMEOUT(!player->snapshot().playing, 3000);
        QTest::mouseClick(viewer.windowHandle(), Qt::LeftButton, {}, QPoint(400, 240)); QTRY_VERIFY_WITH_TIMEOUT(player->snapshot().playing, 3000);
        QTest::keyClick(window.windowHandle(), Qt::Key_Escape); QCOMPARE(closed.size(), 1); QVERIFY(viewer.isHidden());
        QTemporaryDir directory; const auto picture = directory.filePath("un.png"); { QImage image(64, 36, QImage::Format_RGB32); image.fill(Qt::red); QVERIFY(image.save(picture)); }
        ImageViewer images(&window); images.setAttribute(Qt::WA_NativeWindow); QSignalSpy left(&images, &ImageViewer::closed); images.open({picture}, 0); QVERIFY(images.isVisible());
        QCOMPARE(QGuiApplication::modalWindow(), nullptr);
        QTest::keyClick(window.windowHandle(), Qt::Key_Escape); QCOMPARE(left.size(), 1); QVERIFY(images.isHidden());
    }
    void fullScreenViewerPlaysAtItsOwnSizeWalksThePlaylistAndHandsThePositionBack() {
        QTemporaryDir directory; const auto second = directory.filePath(QStringLiteral("Deuxième clip.mp4")); QVERIFY(QFile::copy(m_source, second));
        ClipViewer viewer(nullptr); viewer.setAttribute(Qt::WA_DontShowOnScreen); viewer.resize(960, 576);
        QSignalSpy closed(&viewer, &ClipViewer::closed), viewed(&viewer, &ClipViewer::viewed);
        auto* player = viewer.findChild<ClipPlayer*>(); QVERIFY(player);
        viewer.open({m_source, second}, 0); QVERIFY(viewer.isVisible());
        // Opened, it plays by itself, at the size of the window: three times the clip here.
        QTRY_VERIFY_WITH_TIMEOUT(player->snapshot().playing && player->snapshot().positionMs > 200, 5000); QCOMPARE(viewed.size(), 1); QCOMPARE(viewed.first().first().toString(), m_source);
        QTRY_COMPARE_WITH_TIMEOUT(viewer.image().size(), QSize(960, 576), 3000);
        QCOMPARE(static_cast<ElideLabel*>(viewer.findChild<QLabel*>("viewer-title"))->fullText(), QStringLiteral("Original avec été")); QCOMPARE(viewer.findChild<QLabel*>("viewer-count")->text(), QStringLiteral("1 sur 2"));
        QVERIFY(viewer.grab().save(previewPath("viewer.png")));
        QTest::keyClick(&viewer, Qt::Key_Space); QTRY_VERIFY_WITH_TIMEOUT(!player->snapshot().playing && !player->snapshot().loading, 3000);
        const auto paused = player->snapshot().positionMs; const auto frame = qRound64(1000.0 / m_info.fps);
        // One image forward, one back: the two keys around the left hand's forward key, then their buttons.
        const auto keys = stepKeys(); auto* stepNext = viewer.findChild<QPushButton*>("viewer-frame-next"); auto* stepPrevious = viewer.findChild<QPushButton*>("viewer-frame-previous");
        QTest::keyClick(&viewer, keys.forward); QTRY_COMPARE_WITH_TIMEOUT(player->snapshot().positionMs, paused + frame, 3000); QTest::keyClick(&viewer, keys.back); QTRY_COMPARE_WITH_TIMEOUT(player->snapshot().positionMs, paused, 3000);
        stepNext->click(); QTRY_COMPARE_WITH_TIMEOUT(player->snapshot().positionMs, paused + frame, 3000); stepPrevious->click(); QTRY_COMPARE_WITH_TIMEOUT(player->snapshot().positionMs, paused, 3000);
        QCOMPARE(stepNext->toolTip(), QStringLiteral("Image suivante (%1)").arg(keys.forwardLabel)); QCOMPARE(stepPrevious->toolTip(), QStringLiteral("Image précédente (%1)").arg(keys.backLabel));
        // Volume: the slider, the wheel wherever the pointer is, and the mute button. The clip is not touched.
        QSignalSpy volume(&viewer, &ClipViewer::volumeChanged); auto* level = viewer.findChild<QSlider*>("viewer-volume"); auto* mute = viewer.findChild<QPushButton*>("viewer-mute"); auto* bar = viewer.findChild<QSlider*>("viewer-seek");
        // Sent through the window, as the mouse does: only such a wheel event travels from a control up to the viewer.
        const auto wheel = [&viewer](QWidget* target, int delta) { const QPoint spot = target == &viewer ? QPoint(viewer.width() / 2, viewer.height() / 2) : target->mapTo(&viewer, QPoint(4, 4)); QTest::wheelEvent(viewer.windowHandle(), QPointF(spot), QPoint(0, delta)); QCoreApplication::processEvents(); };
        QCOMPARE(viewer.volume(), 100); QCOMPARE(level->value(), 100); QCOMPARE(player->volume(), 1.0);
        level->setValue(60); QCOMPARE(viewer.volume(), 60); QVERIFY(qAbs(player->volume() - 0.36) < 1e-6); QCOMPARE(volume.size(), 1); QCOMPARE(volume.first().first().toInt(), 60);
        wheel(&viewer, 120); QCOMPARE(viewer.volume(), 65); wheel(&viewer, -240); QCOMPARE(viewer.volume(), 55); QCOMPARE(level->value(), 55);
        const int placed = bar->value(); wheel(bar, 120); QCOMPARE(viewer.volume(), 60); QCOMPARE(bar->value(), placed); wheel(level, 120); QCOMPARE(viewer.volume(), 65);
        // A touchpad sends parts of a notch: they add up.
        wheel(&viewer, 60); QCOMPARE(viewer.volume(), 65); wheel(&viewer, 60); QCOMPARE(viewer.volume(), 70);
        mute->click(); QVERIFY(viewer.muted()); QCOMPARE(player->volume(), 0.0); QCOMPARE(viewer.volume(), 70); QCOMPARE(level->value(), 70);
        wheel(&viewer, -120); QVERIFY(viewer.muted()); QCOMPARE(viewer.volume(), 65); QCOMPARE(player->volume(), 0.0);
        QTest::keyClick(&viewer, Qt::Key_M); QVERIFY(!viewer.muted()); QVERIFY(qAbs(player->volume() - 0.65 * 0.65) < 1e-6);
        mute->click(); wheel(&viewer, 120); QVERIFY(!viewer.muted()); QCOMPARE(viewer.volume(), 70);
        for (int notch = 0; notch < 30; ++notch) wheel(&viewer, -120);
        QCOMPARE(viewer.volume(), 0); QCOMPARE(player->volume(), 0.0); mute->click(); QCOMPARE(viewer.volume(), 50); viewer.setVolume(100); QCOMPARE(player->volume(), 1.0);
        // The level moves in a ramp across a block of samples, never in one jump.
        std::vector<float> block(960, 1.f); QCOMPARE(applyGain(block.data(), 480, 1.f, 1.f), 1.f); QCOMPARE(block[0], 1.f); QCOMPARE(applyGain(block.data(), 480, 1.f, 0.25f), 0.25f);
        QVERIFY(block[0] < 1.f && block[0] > 0.99f); QVERIFY(qAbs(block[959] - 0.25f) < 1e-4f); for (int frame = 1; frame < 480; ++frame) { QVERIFY(block[2 * frame] < block[2 * frame - 2]); QCOMPARE(block[2 * frame + 1], block[2 * frame]); }
        QVERIFY(viewer.grab().save(previewPath("viewer-paused.png")));
        QTest::keyClick(&viewer, Qt::Key_Home); QTRY_COMPARE_WITH_TIMEOUT(player->snapshot().positionMs, qint64(0), 3000);
        // Another size of window, as on another screen: the same clip, redrawn for it.
        viewer.resize(640, 384); QTRY_COMPARE_WITH_TIMEOUT(viewer.image().size(), QSize(640, 384), 3000); QCOMPARE(player->snapshot().info.path, m_source);
        auto* seek = viewer.findChild<QSlider*>("viewer-seek"); QCOMPARE(seek->maximum(), int(m_info.durationMs)); emit seek->sliderMoved(1500); QTRY_COMPARE_WITH_TIMEOUT(player->snapshot().positionMs, qint64(1500), 3000);
        // The next clip of the list, then back; the ends of the list stay where they are.
        QTest::keyClick(&viewer, Qt::Key_PageDown); QCOMPARE(viewer.currentPath(), second); QCOMPARE(viewer.findChild<QLabel*>("viewer-count")->text(), QStringLiteral("2 sur 2"));
        QTRY_VERIFY_WITH_TIMEOUT(player->snapshot().playing && player->snapshot().info.path == second, 5000); QCOMPARE(viewed.size(), 2);
        QTest::keyClick(&viewer, Qt::Key_PageDown); QCOMPARE(viewer.currentPath(), second); QVERIFY(!viewer.findChild<QPushButton*>("viewer-next")->isEnabled());
        viewer.findChild<QPushButton*>("viewer-previous")->click(); QCOMPARE(viewer.currentPath(), m_source); QTRY_VERIFY_WITH_TIMEOUT(player->snapshot().playing, 5000);
        QTest::keyClick(&viewer, Qt::Key_Escape); QCOMPARE(closed.size(), 1); QCOMPARE(closed.first().first().toString(), m_source); QVERIFY(viewer.isHidden()); QVERIFY(!player->snapshot().loaded); QVERIFY(viewer.image().isNull());
        // From the editor: the edit is what is shown, from where the editor was.
        auto edit = defaultEdit(m_info); edit.crop = {80, 48, 96, 96}; edit.startMs = 500; edit.endMs = 2500;
        viewer.open({m_source}, 0, edit, 1200); QTRY_VERIFY_WITH_TIMEOUT(player->snapshot().playing && player->snapshot().positionMs >= 1200, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(viewer.image().size(), QSize(384, 384), 3000); QCOMPARE(seek->maximum(), 2000); QVERIFY(viewer.findChild<QLabel*>("viewer-count")->isHidden()); QVERIFY(viewer.findChild<QPushButton*>("viewer-next")->isHidden());
        QTest::keyClick(&viewer, Qt::Key_Space); QTRY_VERIFY_WITH_TIMEOUT(!player->snapshot().playing && !player->snapshot().loading, 3000); const auto stopped = player->snapshot().positionMs;
        viewer.findChild<QPushButton*>("viewer-close")->click(); QCOMPARE(closed.size(), 2); QCOMPARE(closed.last()[1].toLongLong(), stopped); QVERIFY(stopped >= 1200 && stopped <= 2500);
        QCOMPARE(digest(m_source), m_digest);
    }
    void fullScreenOpensFromTheLibraryAndShowsTheEditorsResult() {
        QTemporaryDir directory; const auto first = directory.filePath("Premier.mp4"), second = directory.filePath("Second.mp4"); QVERIFY(QFile::copy(m_source, first)); QVERIFY(QFile::copy(m_source, second));
        ConfigStore store(directory.filePath("config")); auto config = AppConfig::defaults(); config.libraryPath = directory.path(); QString error; QVERIFY(store.save(config, error));
        MainWindow window(directory.filePath("config")); window.setAttribute(Qt::WA_DontShowOnScreen); window.show();
        auto* list = window.findChild<ClipListView*>("clip-library"); QTRY_COMPARE_WITH_TIMEOUT(clipPaths(list).size(), 2, 3000); const auto listed = clipPaths(list);
        // The round button on a thumbnail plays that clip; the others listed follow it.
        const QPointF spot = list->visualRect(list->clips()->index(1, 0)).topLeft() + QPointF(70, 30); QHoverEvent hover(QEvent::HoverMove, spot, list->viewport()->mapToGlobal(spot), QPointF(-1, -1)); QApplication::sendEvent(list->viewport(), &hover);
        QTest::mouseMove(list->viewport(), spot.toPoint()); QVERIFY(window.grab().save(previewPath("library-hover.png")));
        emit list->actionRequested(ClipRowDelegate::Play, listed[1], {});
        auto* viewer = window.findChild<ClipViewer*>(); QVERIFY(viewer); QVERIFY(viewer->isVisible()); QCOMPARE(viewer->currentPath(), listed[1]); QCOMPARE(viewer->findChild<QLabel*>("viewer-count")->text(), QStringLiteral("2 sur 2"));
        // Over the main window, not in a window of its own: Discord lists a single Clipsapp to share.
        QVERIFY(!viewer->isWindow()); QCOMPARE(viewer->window(), &window); QCOMPARE(viewer->geometry(), window.rect());
        auto* showing = viewer->findChild<ClipPlayer*>(); QTRY_VERIFY_WITH_TIMEOUT(showing->snapshot().playing && !viewer->image().isNull(), 5000);
        // The window finds its size: the image follows, without loading the clip again.
        viewer->resize(600, 360); const auto ratio = viewer->devicePixelRatioF(); const QSize screen(qRound(600 * ratio), qRound(360 * ratio));
        QTRY_COMPARE_WITH_TIMEOUT(viewer->image().size(), screen, 3000); QVERIFY(showing->snapshot().playing);
        QCOMPARE(viewer->volume(), 100); viewer->findChild<QSlider*>("viewer-volume")->setValue(40);
        QTest::keyClick(viewer, Qt::Key_PageUp); QCOMPARE(viewer->currentPath(), listed[0]); QTest::keyClick(viewer, Qt::Key_Escape); QVERIFY(viewer->isHidden());
        // The level chosen is kept for the next viewing, and for the next launch.
        { AppConfig kept; QString problem; QVERIFY(ConfigStore(directory.filePath("config")).load(kept, problem)); QCOMPARE(kept.playbackVolume, 40); }
        // Space on the selected clip does the same.
        list->setCurrentIndex(list->clips()->index(list->rowOf(first), 0)); int spaces = 0;
        for (auto* shortcut : list->findChildren<QShortcut*>()) if (shortcut->key() == QKeySequence(Qt::Key_Space)) { ++spaces; emit shortcut->activated(); }
        QCOMPARE(spaces, 1); QVERIFY(viewer->isVisible()); QCOMPARE(viewer->currentPath(), first); QCOMPARE(viewer->volume(), 40); QVERIFY(qAbs(showing->volume() - 0.16) < 1e-6); QTest::keyClick(viewer, Qt::Key_Escape); QVERIFY(viewer->isHidden());
        // From the editor, the result is what plays: cropped, from where the editor is. Leaving puts the editor where the viewing stopped.
        emit list->openRequested(first); auto* editor = window.findChild<ClipEditor*>(); auto* width = editor->findChild<QSpinBox*>("crop-width"); QTRY_VERIFY_WITH_TIMEOUT(width->isEnabled(), 5000);
        auto* button = editor->findChild<QPushButton*>("editor-full-screen"); QVERIFY(button); QVERIFY(button->isEnabled()); width->setValue(160);
        auto* editing = editor->findChild<ClipPlayer*>(); editing->seek(1200); QTRY_VERIFY_WITH_TIMEOUT(!editing->snapshot().loading && editing->snapshot().positionMs == 1200, 3000);
        button->click(); QVERIFY(viewer->isVisible()); QCOMPARE(viewer->currentPath(), first); QVERIFY(viewer->findChild<QLabel*>("viewer-count")->isHidden());
        QTRY_VERIFY_WITH_TIMEOUT(showing->snapshot().playing && showing->snapshot().positionMs >= 1200, 5000);
        // Opened again, the viewer covers the whole window once more.
        QCOMPARE(viewer->geometry(), window.rect()); const QSize covered(qRound(viewer->width() * ratio), qRound(viewer->height() * ratio));
        QTRY_COMPARE_WITH_TIMEOUT(viewer->image().size(), QSize(160, 192).scaled(covered, Qt::KeepAspectRatio), 3000);
        QTest::keyClick(viewer, Qt::Key_Space); QTRY_VERIFY_WITH_TIMEOUT(!showing->snapshot().playing && !showing->snapshot().loading, 3000); const auto stopped = showing->snapshot().positionMs; QVERIFY(stopped >= 1200);
        QTest::keyClick(viewer, Qt::Key_Escape); QVERIFY(viewer->isHidden()); QTRY_COMPARE_WITH_TIMEOUT(editing->snapshot().positionMs, stopped, 3000); QVERIFY(!editing->snapshot().playing); QCOMPARE(editor->currentEdit().crop.width(), 160);
        QCOMPARE(digest(first), m_digest); window.close();
    }
    void updateIsOfferedThenFetchedCheckedAndPutInPlaceOnlyWhenAsked() {
        QTemporaryDir directory; const QDir install(directory.filePath("Clipsapp installé")), payload(directory.filePath("payload/Clipsapp"));
        const auto write = [](const QString& path, const QByteArray& content) { QDir().mkpath(QFileInfo(path).absolutePath()); QFile file(path); return file.open(QIODevice::WriteOnly) && file.write(content) == content.size(); };
        const auto read = [](const QString& path) { QFile file(path); return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("<absent>"); };
        QVERIFY(write(install.filePath("Clipsapp.exe"), "ancienne version")); QVERIFY(write(install.filePath("manifest.txt"), "Clipsapp.exe\nmanifest.txt\n"));
        QVERIFY(write(payload.filePath("Clipsapp.exe"), "nouvelle version")); QVERIFY(write(payload.filePath("platforms/qwindows.dll"), QByteArray(300000, 'q'))); QVERIFY(write(payload.filePath("manifest.txt"), "Clipsapp.exe\nplatforms/qwindows.dll\nmanifest.txt\n"));
        // The archive is made as scripts/release-windows.ps1 makes it, with the tar that Windows provides:
        // a name without a version, and one folder named Clipsapp that holds the application.
        const auto archive = directory.filePath("Clipsapp-windows-x64.zip"); QProcess tar; tar.setWorkingDirectory(directory.filePath("payload"));
        tar.start(QDir(qEnvironmentVariable("SystemRoot", "C:/Windows")).filePath("System32/tar.exe"), {"-a", "-c", "-f", QDir::toNativeSeparators(archive), "Clipsapp"}); QVERIFY(tar.waitForFinished(15000)); QCOMPARE(tar.exitCode(), 0);
        QFile packed(archive); QVERIFY(packed.open(QIODevice::ReadOnly)); const auto bytes = packed.readAll(); packed.close(); QVERIFY(bytes.size() > 100);
        const auto feed = [&](const QString& name, const QString& tag, const QByteArray& hash) {
            const QJsonObject asset{{"name", "Clipsapp-windows-x64.zip"}, {"state", "uploaded"}, {"size", bytes.size()}, {"digest", QStringLiteral("sha256:") + QString::fromLatin1(hash)}, {"browser_download_url", QUrl::fromLocalFile(archive).toString()}};
            const QJsonObject release{{"tag_name", tag}, {"name", "Clipsapp " + tag}, {"body", QStringLiteral("## Nouveautés\n\n- Ralenti à 0,5×\n- Capture d'une image")}, {"html_url", "https://github.com/ami/Clipsapp/releases"}, {"draft", false}, {"prerelease", false}, {"assets", QJsonArray{asset}}};
            const auto path = directory.filePath(name); return write(path, QJsonDocument(release).toJson()) ? QUrl::fromLocalFile(path) : QUrl();
        };
        const auto fingerprint = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
        using State = UpdateService::State;
        {
            // The same version, or an older one, is no update.
            UpdateService service("99.0.0", install.path()); service.setFeed(feed("same.json", "v99.0", fingerprint)); QSignalSpy current(&service, &UpdateService::upToDate), offered(&service, &UpdateService::available);
            QVERIFY(service.enabled()); service.check(true); QTRY_COMPARE_WITH_TIMEOUT(current.size(), 1, 5000); QCOMPARE(offered.size(), 0); QCOMPARE(service.state(), State::Idle);
            UpdateService silent("1.0", install.path()); QVERIFY(!silent.enabled()); silent.check(true); QCOMPARE(silent.state(), State::Idle);
        }
        {
            // An archive that is not the one published is thrown away: nothing is unpacked, nothing replaced.
            UpdateService service("0.8.0", install.path()); service.setFeed(feed("altered.json", "v99.0.0", QByteArray(64, '0'))); QSignalSpy offered(&service, &UpdateService::available);
            service.check(); QTRY_COMPARE_WITH_TIMEOUT(offered.size(), 1, 5000); service.download(); QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 15000);
            QCOMPARE(service.state(), State::Failed); QVERIFY(service.error().contains(QStringLiteral("publiée"))); QVERIFY(!QDir(install.filePath(".update/new")).exists()); QCOMPARE(read(install.filePath("Clipsapp.exe")), QByteArray("ancienne version"));
            QString error; QVERIFY(!service.install(error));
        }
        UpdateService service("0.8.0", install.path()); service.setFeed(feed("latest.json", "v99.0.0", fingerprint)); QSignalSpy offered(&service, &UpdateService::available);
        service.check(); QTRY_COMPARE_WITH_TIMEOUT(offered.size(), 1, 5000); QCOMPARE(service.state(), State::Available); QCOMPARE(service.info().version, QVersionNumber(99, 0, 0)); QCOMPARE(service.info().bytes, qint64(bytes.size()));
        // Found again at the next check, the same version is not announced twice; asked by hand, it is shown.
        service.check(); QTRY_COMPARE_WITH_TIMEOUT(service.state(), State::Available, 5000); QCOMPARE(offered.size(), 1); service.check(true); QTRY_COMPARE_WITH_TIMEOUT(offered.size(), 2, 5000);
        service.download(); QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 20000); QVERIFY2(service.state() == State::Ready, qPrintable(service.error())); QCOMPARE(service.receivedBytes(), qint64(bytes.size()));
        // Ready is not installed: the files in place are still those of the old version.
        QCOMPARE(read(install.filePath("Clipsapp.exe")), QByteArray("ancienne version")); QVERIFY(!QFile::exists(install.filePath("platforms/qwindows.dll")));
        QString error; QVERIFY2(service.install(error), qPrintable(error)); QCOMPARE(read(install.filePath("Clipsapp.exe")), QByteArray("nouvelle version")); QCOMPARE(read(install.filePath("platforms/qwindows.dll")).size(), 300000); QCOMPARE(service.state(), State::Idle);
        clearUpdateLeftovers(install.path()); QVERIFY(!QDir(install.filePath(".update")).exists());

        // In the window: a quiet button in the side bar, a notification, and a dialog that installs nothing by itself.
        ConfigStore store(directory.filePath("config")); auto config = AppConfig::defaults(); config.libraryPath = directory.filePath("clips"); QVERIFY(QDir().mkpath(config.libraryPath)); QVERIFY(store.save(config, error));
        MainWindow window(directory.filePath("config")); window.setAttribute(Qt::WA_DontShowOnScreen); window.show();
        auto* button = window.findChild<QPushButton*>("update-available"); auto* section = window.findChild<QAbstractButton*>("check-updates"); QVERIFY(button->isHidden()); QVERIFY(!section->isVisibleTo(&window));
        window.followUpdates({}, feed("window.json", "v99.0.0", fingerprint)); QTRY_VERIFY_WITH_TIMEOUT(!button->isHidden(), 5000); QCOMPARE(button->text(), QStringLiteral("Mise à jour 99.0.0")); QVERIFY(section->isChecked());
        window.setPage(MainWindow::Settings); window.findChild<SettingsPage*>()->showTab(2); QCoreApplication::processEvents(); QVERIFY(window.grab().save(previewPath("settings-updates.png")));
        QCOMPARE(window.findChild<QLabel*>("current-version")->text(), QStringLiteral("Version installée : %1").arg(CLIPSAPP_VERSION));
        bool seen = false;
        QTimer::singleShot(300, &window, [&] {
            auto* dialog = window.findChild<QDialog*>("update-dialog"); if (!dialog) return; seen = true;
            // The notes wait for the restart: here, only how to get the version.
            const bool complete = !dialog->findChild<QLabel*>("update-notes") &&dialog->findChild<QLabel*>("update-status")->text().contains(formatBytes(bytes.size())) && dialog->findChild<QPushButton*>("update-action")->text() == QStringLiteral("Télécharger") && dialog->findChild<QWidget*>("update-progress")->isHidden();
            seen = complete && dialog->grab().save(previewPath("update-dialog.png")); dialog->findChild<QPushButton*>("update-later")->click();
        });
        button->click(); QVERIFY(seen); QVERIFY(!window.relaunchRequested()); QVERIFY(!button->isHidden()); QCOMPARE(window.updates()->state(), State::Available);
        window.close();
    }
    void stepKeysAreTheSameTwoKeysOnEveryKeyboard() {
        // AZERTY names them A and E, QWERTY Q and E: the first and third keys of the top letter row.
        const auto azerty = stepKeysFor({'A', 'a'}, {'E', 'e'}); QCOMPARE(azerty.back, Qt::Key_A); QCOMPARE(azerty.forward, Qt::Key_E); QCOMPARE(azerty.backLabel, QString("A")); QCOMPARE(azerty.forwardLabel, QString("E"));
        const auto qwerty = stepKeysFor({'Q', 'q'}, {'E', 'e'}); QCOMPARE(qwerty.back, Qt::Key_Q); QCOMPARE(qwerty.forward, Qt::Key_E); QCOMPARE(qwerty.backLabel, QString("Q"));
        // Another alphabet: the Latin key answers, the letter printed on it is shown.
        const auto russian = stepKeysFor({'Q', 0x439}, {'E', 0x443}); QCOMPARE(russian.back, Qt::Key_Q); QCOMPARE(russian.forward, Qt::Key_E); QCOMPARE(russian.backLabel, QString(QChar(0x419))); QCOMPARE(russian.forwardLabel, QString(QChar(0x423)));
        // Dvorak has punctuation there; a dead key shows the key itself; an unknown layout falls back on Q and E.
        const auto dvorak = stepKeysFor({0xDE, '\''}, {0xBE, '.'}); QCOMPARE(dvorak.back, Qt::Key_Apostrophe); QCOMPARE(dvorak.forward, Qt::Key_Period); QCOMPARE(dvorak.backLabel, QString("'"));
        const auto dead = stepKeysFor({'A', 0x80000000u | '^'}, {'E', 'e'}); QCOMPARE(dead.back, Qt::Key_A); QCOMPARE(dead.backLabel, QString("A"));
        const auto unknown = stepKeysFor({}, {}); QCOMPARE(unknown.back, Qt::Key_Q); QCOMPARE(unknown.forward, Qt::Key_E);
        // On this machine, with the keyboard in use.
        const auto here = stepKeys(); QVERIFY(here.back != here.forward); QVERIFY(!here.backLabel.isEmpty() && !here.forwardLabel.isEmpty());
        qInfo().noquote() << "Step keys with this keyboard:" << here.backLabel << "/" << here.forwardLabel;
        QKeyEvent back(QEvent::KeyPress, here.back, Qt::NoModifier), forward(QEvent::KeyPress, here.forward, Qt::NoModifier), other(QEvent::KeyPress, Qt::Key_K, Qt::NoModifier), held(QEvent::KeyPress, here.back, Qt::ControlModifier);
        QCOMPARE(frameStep(&back), -1); QCOMPARE(frameStep(&forward), 1); QCOMPARE(frameStep(&other), 0); QCOMPARE(frameStep(&held), 0);
#ifdef Q_OS_WIN
        // A real key press carries its place on the keyboard, and that place decides.
        QKeyEvent first(QEvent::KeyPress, Qt::Key_Z, Qt::NoModifier, 0x10, 0, 0), third(QEvent::KeyPress, Qt::Key_Z, Qt::NoModifier, 0x12, 0, 0), elsewhere(QEvent::KeyPress, here.back, Qt::NoModifier, 0x2C, 0, 0);
        QCOMPARE(frameStep(&first), -1); QCOMPARE(frameStep(&third), 1); QCOMPARE(frameStep(&elsewhere), 0);
#endif
    }
    void replayStripWritesEveryStateInFull() {
        QWidget board; board.setAttribute(Qt::WA_DontShowOnScreen); board.resize(1134, 8 * 68 + 8); QList<ReplayStrip*> strips;
        const auto add = [&](const ReplayView& view) { auto* strip = new ReplayStrip(&board); strip->setGeometry(0, 8 + int(strips.size()) * 68, 1134, 60); strip->apply(view); strips.append(strip); return strip; };
        ReplayView view; view.profileSummary = QStringLiteral("Profil Principal · Écran 1 · 60 dernières secondes · 3 pistes"); view.liveSummary = QStringLiteral("Valorant détecté · 1080p 60 FPS · NVENC"); view.hotkey = "Ctrl+Alt+F10"; view.capacity = 60;
        const auto primary = [](ReplayStrip* strip) { return strip->findChild<QPushButton*>("replay-primary"); }; const auto replaySwitch = [](ReplayStrip* strip) { return strip->findChild<QCheckBox*>("replay-switch"); };
        auto* idle = add(view); QCOMPARE(primary(idle)->accessibleName(),QStringLiteral("Sauvegarder le clip")); QVERIFY(!primary(idle)->isEnabled()); QVERIFY(!replaySwitch(idle)->isChecked()); QVERIFY(replaySwitch(idle)->isEnabled());
        view.state = ReplayView::Starting; auto* starting = add(view); QVERIFY(!primary(starting)->isEnabled()); QVERIFY(replaySwitch(starting)->isChecked()); QVERIFY(replaySwitch(starting)->toolTip().contains(QStringLiteral("Annuler le démarrage du replay")));
        view.state = ReplayView::Running; view.canSave = true; view.seconds = 42.2; view.bytes = 137888563; auto* filling = add(view);
        QVERIFY(primary(filling)->isEnabled()); QVERIFY(replaySwitch(filling)->toolTip().contains(QStringLiteral("Arrêter le replay"))); QVERIFY(replaySwitch(filling)->accessibleDescription().contains("00:42 / 01:00"));
        view.seconds = 60.4; view.bytes = 197132288; auto* full = add(view); QVERIFY(replaySwitch(full)->accessibleDescription().contains("01:00 / 01:00"));
        view.saving = true; auto* saving = add(view); QVERIFY(primary(saving)->toolTip().contains(QStringLiteral("Écriture"))); QVERIFY(!primary(saving)->isEnabled());
        view.saving = false; view.warning = QStringLiteral("La capture de fenêtre ajoute un cadre jaune aux clips."); view.canFixWarning = true; auto* warned = add(view);
        QSignalSpy wholeScreen(warned, &ReplayStrip::fullScreenRequested); QVERIFY(!warned->findChild<QPushButton*>("replay-capture-screen")->isHidden()); warned->findChild<QPushButton*>("replay-capture-screen")->click(); QCOMPARE(wholeScreen.size(), 1);
        QVERIFY(full->findChild<QPushButton*>("replay-capture-screen")->isHidden());
        // An error offers to try again, and the settings, where it is said.
        view = {}; view.state = ReplayView::Error; view.error = QStringLiteral("L'encodeur NVENC ne répond plus. Les clips déjà sauvegardés ne sont pas touchés."); auto* failed = add(view);
        QSignalSpy retried(failed, &ReplayStrip::startRequested), settings(failed, &ReplayStrip::settingsRequested); QVERIFY(!replaySwitch(failed)->isChecked());QVERIFY(replaySwitch(failed)->toolTip().contains("NVENC"));
        failed->findChild<QPushButton*>("replay-retry")->click(); failed->findChild<QPushButton*>("replay-open-settings")->click(); QCOMPARE(retried.size(), 1); QCOMPARE(settings.size(), 1);
        view = {}; view.state = ReplayView::Stopping; auto* stopping = add(view); QVERIFY(!primary(stopping)->isEnabled()); QVERIFY(!replaySwitch(stopping)->isEnabled());
        // The save button saves while the replay runs; the switch starts and stops it.
        QSignalSpy saved(full, &ReplayStrip::saveRequested), started(idle, &ReplayStrip::startRequested), stopped(full, &ReplayStrip::stopRequested); primary(full)->click(); replaySwitch(idle)->click(); replaySwitch(full)->click();
        QCOMPARE(saved.size(), 1); QCOMPARE(started.size(), 1); QCOMPARE(stopped.size(), 1);
        board.show(); QTest::qWait(50); QVERIFY(board.grab().save(previewPath("replay-strip-states.png")));
    }
    void rapidSeeksKeepTheUiResponsiveAndTheLastRequestWins() {
        ClipPlayer player(nullptr, false); player.load(m_source); QTRY_VERIFY_WITH_TIMEOUT(player.snapshot().loaded, 3000);
        int ticks = 0; QTimer timer; timer.setInterval(5); connect(&timer, &QTimer::timeout, this, [&ticks] { ++ticks; }); timer.start();
        for (int i = 0; i < 16; ++i) { player.seek((i % 3) * 500); QTest::qWait(2); }
        player.seek(1700); QCOMPARE(player.snapshot().positionMs, qint64(1700));
        QTRY_VERIFY_WITH_TIMEOUT(!player.snapshot().loading, 3000); QCOMPARE(player.snapshot().positionMs, qint64(1700)); QVERIFY(player.snapshot().error.isEmpty()); QVERIFY(ticks > 0); player.close();
    }
    void previewsAndWhatWasReadOfEachClipAreKeptForTheNextLaunch() {
        QTemporaryDir directory; const auto storage = directory.filePath("cache"), key = ThumbnailCache::keyFor(m_source);
        const auto changing = directory.filePath("change.mp4"); QVERIFY(QFile::copy(m_source, changing)); const auto changingKey = ThumbnailCache::keyFor(changing);
        {
            ThumbnailCache cache; cache.setStorage(storage); QVERIFY(!cache.preview(key));
            cache.request(key, m_source); QTRY_VERIFY_WITH_TIMEOUT(cache.preview(key) && !cache.preview(key)->image.isNull(), 5000);
            cache.request(changingKey, changing); QTRY_VERIFY_WITH_TIMEOUT(cache.preview(changingKey), 5000);
        }
        QVERIFY(QFile::exists(QDir(storage).filePath("index.json"))); QCOMPARE(QDir(storage).entryList({"*.jpg"}, QDir::Files).size(), 2);
        // Known at once on the next launch, the clip is not read again: a request for it goes nowhere.
        { QFile file(changing); QVERIFY(file.open(QIODevice::Append)); file.write("plus long"); }
        ThumbnailCache again; again.setStorage(storage); QSignalSpy ready(&again, &ThumbnailCache::ready);
        QVERIFY(again.meta(key)); QCOMPARE(again.meta(key)->size, m_info.size); QCOMPARE(again.meta(key)->tracks, 3); QCOMPARE(again.meta(key)->durationMs, m_info.durationMs);
        const auto* preview = again.preview(key); QVERIFY(preview); QVERIFY(!preview->image.isNull()); QVERIFY(preview->image.width() <= 128);
        again.request(key, directory.filePath("absent.mp4")); QTest::qWait(300); QCOMPARE(ready.size(), 0);
        // A clip that changed since is forgotten, preview included; the next reading starts afresh.
        QTRY_VERIFY_WITH_TIMEOUT(!again.meta(changingKey), 3000); QVERIFY(!again.preview(changingKey));
        QTRY_COMPARE_WITH_TIMEOUT(QDir(storage).entryList({"*.jpg"}, QDir::Files).size(), 1, 3000);
    }
    void libraryFollowsWhatTheExplorerAddsRenamesAndRemoves() {
        QTemporaryDir directory; const auto library = directory.filePath("clips"); QVERIFY(QDir().mkpath(library + "/Jeu"));
        ConfigStore store(directory.filePath("config")); auto config = AppConfig::defaults(); config.libraryPath = library; QString error; QVERIFY(store.save(config, error));
        MainWindow window(directory.filePath("config")); window.setAttribute(Qt::WA_DontShowOnScreen); window.show();
        auto* list = window.findChild<ClipListView*>("clip-library"); auto* oldCopies = window.findChild<QWidget*>("compressor-old-copies"); auto* cache = window.findChild<ThumbnailCache*>(); QVERIFY(list); QVERIFY(oldCopies); QVERIFY(cache);
        QTest::qWait(300); QVERIFY(clipPaths(list).isEmpty());
        // Copied by hand into a game folder, the clip shows without anything to refresh.
        const auto added = QDir(library).filePath("Jeu/Ajout.mp4"); QVERIFY(QFile::copy(m_source, added));
        QTRY_VERIFY_WITH_TIMEOUT(clipPaths(list).contains(added), 5000); QCOMPARE(list->clips()->index(list->rowOf(added), 0).data(ClipRole::Game).toString(), QString("Jeu"));
        QVERIFY(QDir().mkpath(library + "/Partage Discord")); const auto copy = QDir(library).filePath("Partage Discord/Ajout-1.discord.mp4"); QVERIFY(QFile::copy(m_source, copy));
        // A copy left by an earlier version is offered for cleaning on the page of the compressor, never listed as a clip.
        QTRY_VERIFY_WITH_TIMEOUT(!oldCopies->isHidden(), 5000); QVERIFY(!clipPaths(list).contains(copy));
        // Nothing reads the clips while the Explorer works on them: the folders are the user's.
        cache->setActive(false); QTRY_VERIFY_WITH_TIMEOUT(!cache->pending().isRunning(), 3000);
        QVERIFY(QDir(library).rename("Jeu", "Autre jeu")); const auto moved = QDir(library).filePath("Autre jeu/Ajout.mp4");
        QTRY_VERIFY_WITH_TIMEOUT(clipPaths(list).contains(moved) && !clipPaths(list).contains(added), 5000); QCOMPARE(list->clips()->index(list->rowOf(moved), 0).data(ClipRole::Game).toString(), QString("Autre jeu"));
        QVERIFY(QFile::remove(moved)); QVERIFY(QFile::remove(copy)); QTRY_VERIFY_WITH_TIMEOUT(clipPaths(list).isEmpty() && oldCopies->isHidden(), 5000);
        window.close();
    }
    void startupSettingsChooseWhenTheReplayStartsByItself() {
        QTemporaryDir directory; const auto configPath = directory.filePath("config"); QString error;
        { auto config = AppConfig::defaults(); config.libraryPath = directory.filePath("clips"); QVERIFY(ConfigStore(configPath).save(config, error)); }
        MainWindow window(configPath); window.setAttribute(Qt::WA_DontShowOnScreen); window.show(); window.setPage(MainWindow::Settings); window.findChild<QPushButton*>("settings-tab-4")->click();
        auto* settings = window.findChild<SettingsPage*>(); auto* mode = window.findChild<QComboBox*>("auto-replay"); auto* games = window.findChild<QWidget*>("replay-games"); auto* hint = window.findChild<QLabel*>("auto-replay-hint");
        QVERIFY(settings); QVERIFY(mode); QVERIFY(games); QVERIFY(hint);
        // Nothing starts by itself at first; a copy that does not manage the session has no switch for it.
        QCOMPARE(mode->currentData().toString(), QString("off")); QVERIFY(!games->isVisible()); QVERIFY(window.findChild<QCheckBox*>("login-start")->isHidden());
        mode->setCurrentIndex(mode->findData("launch")); QVERIFY(hint->text().contains(QStringLiteral("écran principal"))); QVERIFY(!games->isVisible());
        mode->setCurrentIndex(mode->findData("games")); QVERIFY(games->isVisible()); QVERIFY(hint->text().contains(QStringLiteral("30 secondes")));
        settings->addReplayGame("C:\\Jeux\\Valorant\\VALORANT.exe"); settings->addReplayGame("c:/jeux/valorant/valorant.exe"); settings->addReplayGame("D:/Steam/cs2.exe");
        QVERIFY(window.findChild<QWidget*>("replay-game-1")); QVERIFY(!window.findChild<QWidget*>("replay-game-2"));
        QScrollArea* area = nullptr; for (auto* parent = games->parentWidget(); parent && !area; parent = parent->parentWidget()) area = qobject_cast<QScrollArea*>(parent);
        QVERIFY(area); QTest::qWait(50); area->ensureWidgetVisible(window.findChild<QWidget*>("add-replay-game")); QTest::qWait(50);
        // Laid out, the section stacks its parts without overlap: the choice, its explanation, then the games.
        QVERIFY(mode->mapTo(area, QPoint(0, mode->height())).y() <= hint->mapTo(area, QPoint()).y()); QVERIFY(hint->mapTo(area, QPoint(0, hint->height())).y() <= games->mapTo(area, QPoint()).y());
        QVERIFY(window.grab().save(previewPath("settings-startup.png")));
        window.findChild<QPushButton*>("remove-replay-game-1")->click(); QTRY_VERIFY(!window.findChild<QWidget*>("replay-game-1"));
        QVERIFY(!window.findChild<QWidget*>("savebar")->isHidden()); window.findChild<QPushButton*>("settings-save")->click();
        AppConfig stored; QVERIFY(ConfigStore(configPath).load(stored, error)); QCOMPARE(stored.autoReplay, QString("games")); QCOMPARE(stored.replayGames, QStringList({"C:/Jeux/Valorant/VALORANT.exe"})); QVERIFY(!stored.launchAtLogin);
        // Cancelling brings back what was saved, list of games included.
        window.findChild<QPushButton*>("remove-replay-game-0")->click(); mode->setCurrentIndex(mode->findData("off"));
        window.findChild<QPushButton*>("settings-revert")->click(); QCOMPARE(mode->currentData().toString(), QString("games")); QTRY_VERIFY(window.findChild<QWidget*>("replay-game-0"));
        window.close();
    }
    void aWidgetRaisedAboveTheVideoGetsAWindowWithoutItsParents() {
        // A parent made native is what had Qt complain that a popup's parent "must be a top level window".
        QWidget top; top.setProperty("directVideo", true); top.setAttribute(Qt::WA_DontShowOnScreen); top.resize(320, 200);
        auto* pages = new QStackedWidget(&top); auto* page = new QWidget; pages->addWidget(page); auto* toast = new QLabel(QStringLiteral("Clip sauvegardé"), page);
        top.show(); QCoreApplication::processEvents();
        VideoSurface::raiseAbove(toast);
        QVERIFY(toast->internalWinId()); QVERIFY(!page->internalWinId()); QVERIFY(!pages->internalWinId());
    }
    // Windows keeps its own order among the windows of the widgets raised above a video. The buttons laid over
    // the image of the editor, raised after a first full-screen view, stood in front of the next one as a black rectangle.
    void theFullScreenViewStaysInFrontOfTheButtonsLaidOverTheVideo() {
        // As once a clip was shown by the card: only what is raised above the video gets a window, never its neighbours.
        QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
        QWidget top; top.setProperty("directVideo", true); top.setAttribute(Qt::WA_DontShowOnScreen); top.resize(320, 200);
        auto* page = new QWidget(&top); auto* buttons = new QLabel(QStringLiteral("Cadrer"), page); auto* toast = new QLabel(QStringLiteral("Clip sauvegardé"), page); new QWidget(page);
        auto* view = new QWidget(&top); view->setProperty("windowed", true); view->setAttribute(Qt::WA_DontCreateNativeAncestors); view->setAttribute(Qt::WA_NativeWindow); view->hide();
        top.show(); QCoreApplication::processEvents();
        // Which of two windows of the same parent Windows puts in front.
        const auto inFront = [&top](QWidget* one, QWidget* other) {
            for (HWND window = GetWindow(reinterpret_cast<HWND>(top.winId()), GW_CHILD); window; window = GetWindow(window, GW_HWNDNEXT)) {
                if (window == reinterpret_cast<HWND>(one->internalWinId())) return true;
                if (window == reinterpret_cast<HWND>(other->internalWinId())) return false;
            }
            return false;
        };
        WindowCover cover(view, [] {}); cover.show(); QVERIFY(view->internalWinId()); view->hide(); cover.release();
        // The editor opens a clip: its buttons get their window, in front of everything.
        VideoSurface::raiseAbove(buttons); QVERIFY(buttons->internalWinId()); QVERIFY(inFront(buttons, view));
        // The view comes back, already the last widget of the window for Qt: it goes in front all the same.
        cover.show(); QVERIFY(view->isVisible()); QVERIFY(inFront(view, buttons));
        // And stays there when something else is raised above the video meanwhile.
        VideoSurface::raiseAbove(toast); QVERIFY(toast->internalWinId()); QVERIFY(inFront(view, toast)); QVERIFY(inFront(view, buttons));
        view->hide(); cover.release();
    }
    void theCropIsDrawnWithTheMouseOverTheVideoShownByTheCard() {
        // Shown by the graphics card, the image lies in a window of its own: Windows hands it the mouse, not the view.
        QWidget top; top.resize(640, 400); auto* column = new QVBoxLayout(&top); column->setContentsMargins(40, 60, 40, 20);
        auto* canvas = new VideoCanvas; column->addWidget(canvas);
        top.show(); QVERIFY(QTest::qWaitForWindowExposed(&top));
        auto* surface = canvas->prepareSurface(); if (!surface) QSKIP("This machine shows no clip through its graphics card.");
        QImage image(320, 192, QImage::Format_ARGB32); image.fill(Qt::red);
        canvas->setFrame(image, image.size()); canvas->setCrop(image.rect()); canvas->setCropTool(true); canvas->setDirect(true); QTest::qWait(50);
        QVERIFY(surface->isVisible()); QVERIFY(surface->windowHandle());
        QSignalSpy selected(canvas, &VideoCanvas::cropSelected);
        // Pressed, dragged and let go over the surface, the way the system sends it.
        const auto at = [surface, canvas](QPoint inCanvas) { return surface->mapFrom(canvas, inCanvas); };
        const QPoint from(canvas->width() / 4, canvas->height() / 4), to(canvas->width() * 3 / 4, canvas->height() * 3 / 4);
        QTest::mousePress(surface->windowHandle(), Qt::LeftButton, Qt::NoModifier, at(from)); QTest::mouseMove(surface->windowHandle(), at((from + to) / 2)); QTest::mouseMove(surface->windowHandle(), at(to));
        QTest::mouseRelease(surface->windowHandle(), Qt::LeftButton, Qt::NoModifier, at(to));
        QVERIFY(!selected.isEmpty()); const auto crop = selected.last().first().toRect(); QVERIFY(crop.width() > 60 && crop.width() < 260); QVERIFY(crop.height() > 30);
    }
    void theEditorDrawsAFreeCropWithTheMouseWhereverTheImageIsShown() {
        ClipEditor editor; editor.resize(1100, 760); editor.move(40, 40); editor.show(); QVERIFY(QTest::qWaitForWindowExposed(&editor)); editor.openClip(m_source);
        // Windows answers with what is under the mouse on screen: the editor comes first, above anything else open.
        editor.raise(); editor.activateWindow(); (void)QTest::qWaitForWindowActive(&editor);
        auto* width = editor.findChild<QSpinBox*>("crop-width"); auto* height = editor.findChild<QSpinBox*>("crop-height"); QVERIFY(width); QVERIFY(height);
        QTRY_VERIFY_WITH_TIMEOUT(width->isEnabled() && width->value() == 320, 5000); QTest::qWait(300);
        auto* canvas = editor.findChild<VideoCanvas*>(); QVERIFY(canvas);
        editor.findChild<QPushButton*>("crop-ratio-4")->click(); QTest::qWait(100);
        // The mouse goes to the window Windows finds under it, the card's surface when it shows the image.
        const auto under = [canvas](QPoint inCanvas) {
            const auto global = canvas->mapToGlobal(inCanvas); const double ratio = canvas->devicePixelRatioF();
            auto* widget = QWidget::find(WId(WindowFromPoint(POINT{LONG(global.x() * ratio), LONG(global.y() * ratio)})));
            return std::pair<QWindow*, QPoint>(widget ? widget->windowHandle() : nullptr, widget ? widget->mapFromGlobal(global) : QPoint());
        };
        const QPoint from(canvas->width() * 3 / 10, canvas->height() * 3 / 10), to(canvas->width() * 6 / 10, canvas->height() * 6 / 10);
        const auto start = under(from), middle = under((from + to) / 2), end = under(to);
        if (!start.first || !middle.first || !end.first) QSKIP("Another window covers the editor on this screen: Windows keeps it in front of the tests.");
        QTest::mousePress(start.first, Qt::LeftButton, Qt::NoModifier, start.second); QTest::mouseMove(middle.first, middle.second); QTest::mouseMove(end.first, end.second);
        QTest::mouseRelease(end.first, Qt::LeftButton, Qt::NoModifier, end.second);
        const auto describe = [&] {
            auto* widget = QWidget::find(WId(WindowFromPoint([&] { const auto g = canvas->mapToGlobal(from); return POINT{LONG(g.x() * canvas->devicePixelRatioF()), LONG(g.y() * canvas->devicePixelRatioF())}; }())));
            return QStringLiteral("under the mouse: %1 '%2' · surface %3 visible %4").arg(widget ? widget->metaObject()->className() : "nothing", widget ? widget->objectName() : QString()).arg(canvas->surface() != nullptr).arg(canvas->surface() && canvas->surface()->isVisible());
        };
        QTRY_VERIFY2_WITH_TIMEOUT(width->value() < 300, qPrintable(describe()), 2000); QVERIFY(width->value() > 40); QVERIFY(height->value() < 180);
        editor.suspend();
    }
    void screenshotsHaveTheirPageAndEachPageOffersTheGamesOfWhatItShows() {
        QTemporaryDir directory; const auto library = directory.filePath("clips"); QVERIFY(QDir().mkpath(library + "/ARC Raiders"));
        QVERIFY(QFile::copy(m_source, library + "/ARC Raiders/clip.mp4"));
        QImage picture(160, 90, QImage::Format_RGB32); picture.fill(Qt::darkCyan);
        for (const auto& name : {"/Screenshots/ARC Raiders/vue.png", "/Screenshots/EA SPORTS FC 27/but.png"}) { QVERIFY(QDir().mkpath(QFileInfo(library + name).absolutePath())); QVERIFY(picture.save(library + name)); }
        { auto config = AppConfig::defaults(); config.libraryPath = library; QString error; QVERIFY(ConfigStore(directory.filePath("config")).save(config, error)); }
        MainWindow window(directory.filePath("config")); window.setAttribute(Qt::WA_DontShowOnScreen); window.show();
        auto* clips = window.findChild<ClipListView*>("clip-library"); auto* shots = window.findChild<ClipListView*>("screenshot-library"); QVERIFY(clips); QVERIFY(shots);
        QTRY_COMPARE_WITH_TIMEOUT(clipPaths(clips).size(), 1, 5000); QTRY_COMPARE_WITH_TIMEOUT(clipPaths(shots).size(), 2, 5000);
        // Each page offers the games of what it shows, as filters at its top.
        const auto chips = [&window](const char* strip) { QStringList names; for (auto* chip : window.findChild<QWidget*>(strip)->findChildren<QPushButton*>()) if (!chip->text().isEmpty()) names << chip->text(); return names; };
        QTRY_VERIFY(chips("library-filters").contains("ARC Raiders")); QVERIFY(!chips("library-filters").contains("EA SPORTS FC 27"));
        window.findChild<QPushButton*>("nav-screenshots")->click(); QVERIFY(window.findChild<QWidget*>("screenshots-page")->isVisible());
        QTRY_VERIFY(chips("screenshots-filters").contains("EA SPORTS FC 27")); QVERIFY(chips("screenshots-filters").contains("ARC Raiders"));
        QVERIFY(window.grab().save(previewPath("screenshots.png")));
        // A game of the screenshots filters their list.
        QPushButton* fc = nullptr;
        QTRY_VERIFY((fc = [&window]() -> QPushButton* { for (auto* button : window.findChild<QWidget*>("screenshots-filters")->findChildren<QPushButton*>()) if (button->text() == "EA SPORTS FC 27" && button->isVisible()) return button; return nullptr; }())); fc->click(); QCOMPARE(clipPaths(shots), QStringList({library + "/Screenshots/EA SPORTS FC 27/but.png"}));
        // The page keeps its filter while another is shown.
        window.findChild<QPushButton*>("nav-clips")->click(); QCOMPARE(clipPaths(clips).size(), 1);
        window.findChild<QPushButton*>("nav-screenshots")->click(); QCOMPARE(clipPaths(shots), QStringList({library + "/Screenshots/EA SPORTS FC 27/but.png"}));
        window.close();
    }
    void theScreenshotEditorSavesACroppedCopyAndKeepsTheOriginal() {
        QTemporaryDir directory; const auto original = directory.filePath("ARC Raiders-vue.png");
        QImage picture(400, 200, QImage::Format_RGB32); picture.fill(Qt::red); for (int y = 0; y < 200; ++y) for (int x = 200; x < 400; ++x) picture.setPixelColor(x, y, Qt::blue);
        QVERIFY(picture.save(original)); const auto digestBefore = digest(original);
        ScreenshotEditor editor; editor.setAttribute(Qt::WA_DontShowOnScreen); editor.resize(1100, 700); editor.show(); editor.openImage(original);
        QCOMPARE(editor.imageSize(), QSize(400, 200)); QTRY_VERIFY(editor.findChild<QLabel*>("screenshot-title")->width() > 60);
        auto* save = editor.findChild<QPushButton*>("screenshot-save"); QVERIFY(!save->isEnabled());
        // A square in the middle of the picture: half red, half blue.
        editor.findChild<QPushButton*>("screenshot-ratio-3")->click(); QCOMPARE(editor.crop(), QRect(100, 0, 200, 200)); QVERIFY(save->isEnabled());
        QTest::qWait(50); QVERIFY(editor.grab().save(previewPath("screenshot-editor.png")));
        QSignalSpy saved(&editor, &ScreenshotEditor::saved); save->click();
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 1, 5000); const auto copy = saved.first().first().toString();
        QCOMPARE(copy, directory.filePath("ARC Raiders-vue (recadré).png")); QVERIFY(saved.first().at(1).toString() == original);
        const QImage cropped(copy); QCOMPARE(cropped.size(), QSize(200, 200)); QCOMPARE(cropped.pixelColor(50, 100), QColor(Qt::red)); QCOMPARE(cropped.pixelColor(150, 100), QColor(Qt::blue));
        QCOMPARE(digest(original), digestBefore); QVERIFY(editor.findChild<QWidget*>("screenshot-banner")->isVisible());
        QCOMPARE(ScreenshotEditor::croppedPath(original), directory.filePath("ARC Raiders-vue (recadré 2).png"));
    }
    void theClipEditorKeepsTheFrameShownAmongTheScreenshots() {
        QTemporaryDir directory; const auto library = directory.filePath("clips"); QVERIFY(QDir().mkpath(library + "/ARC Raiders")); const auto clip = library + "/ARC Raiders/clip.mp4"; QVERIFY(QFile::copy(m_source, clip));
        { auto config = AppConfig::defaults(); config.libraryPath = library; QString error; QVERIFY(ConfigStore(directory.filePath("config")).save(config, error)); }
        MainWindow window(directory.filePath("config")); window.setAttribute(Qt::WA_DontShowOnScreen); window.show();
        auto* list = window.findChild<ClipListView*>("clip-library"); QTRY_VERIFY_WITH_TIMEOUT(clipPaths(list).contains(clip), 5000); emit list->openRequested(clip);
        auto* width = window.findChild<QSpinBox*>("crop-width"); QTRY_VERIFY_WITH_TIMEOUT(width->isEnabled() && width->value() == 320, 5000);
        window.findChild<QPushButton*>("editor-screenshot")->click();
        // Taken at the size of the clip, filed with its game, listed among the screenshots.
        const auto folder = library + "/Screenshots/ARC Raiders";
        QTRY_COMPARE_WITH_TIMEOUT(QDir(folder).entryList({"*.png"}, QDir::Files).size(), 1, 5000);
        // The file is listed as soon as it is created: it is read once it is written.
        const auto takenPath = QDir(folder).filePath(QDir(folder).entryList({"*.png"}, QDir::Files).first());
        QTRY_COMPARE_WITH_TIMEOUT(QImage(takenPath).size(), QSize(320, 192), 5000);
        auto* shots = window.findChild<ClipListView*>("screenshot-library"); QTRY_COMPARE_WITH_TIMEOUT(clipPaths(shots).size(), 1, 5000);
        // With a framing set, only the framed part is kept.
        width->setValue(160); window.findChild<QSpinBox*>("crop-height")->setValue(96); window.findChild<QPushButton*>("editor-screenshot")->click();
        QTRY_COMPARE_WITH_TIMEOUT(QDir(folder).entryList({"*.png"}, QDir::Files).size(), 2, 5000);
        bool framed = false; for (const auto& name : QDir(folder).entryList({"*.png"}, QDir::Files)) framed |= QImage(QDir(folder).filePath(name)).size() == QSize(160, 96);
        QVERIFY(framed);
        // A clip larger than the preview of the editor (1280 × 720 at most) is kept at its own size, and framed in its own pixels.
        const auto large = library + "/ARC Raiders/large.mp4";
        { QProcess encoder; encoder.start(QDir(QCoreApplication::applicationDirPath()).filePath("ffmpeg.exe"), {"-nostdin", "-v", "error", "-f", "lavfi", "-i", "testsrc=size=1600x900:rate=30", "-t", "1", "-c:v", "libopenh264", "-pix_fmt", "yuv420p", large});
          QVERIFY(encoder.waitForFinished(30000)); QCOMPARE(encoder.exitCode(), 0); }
        emit list->openRequested(large); QTRY_VERIFY_WITH_TIMEOUT(width->isEnabled() && width->value() == 1600, 8000);
        const auto taken = [&folder](const QSize& size) { for (const auto& name : QDir(folder).entryList({"*.png"}, QDir::Files)) if (QImage(QDir(folder).filePath(name)).size() == size) return true; return false; };
        window.findChild<QPushButton*>("editor-screenshot")->click(); QTRY_VERIFY_WITH_TIMEOUT(taken(QSize(1600, 900)), 8000);
        window.findChild<QSpinBox*>("crop-x")->setValue(800); width->setValue(800); window.findChild<QSpinBox*>("crop-height")->setValue(450); window.findChild<QPushButton*>("editor-screenshot")->click();
        QTRY_VERIFY_WITH_TIMEOUT(taken(QSize(800, 450)), 8000); window.close();
    }
    void aGameKeepsItsOwnVolumesAndTheOthersKeepTheUsualOnes() {
        QTemporaryDir directory; const auto library = directory.filePath("clips");
        const auto arc = library + "/ARC Raiders/arc.mp4", fc = library + "/EA SPORTS FC 27/fc.mp4";
        for (const auto& clip : {arc, fc}) { QVERIFY(QDir().mkpath(QFileInfo(clip).absolutePath())); QVERIFY(QFile::copy(m_source, clip)); }
        const auto configPath = directory.filePath("config"); { auto config = AppConfig::defaults(); config.libraryPath = library; QString error; QVERIFY(ConfigStore(configPath).save(config, error)); }
        MainWindow window(configPath); window.setAttribute(Qt::WA_DontShowOnScreen); window.show();
        auto* list = window.findChild<ClipListView*>("clip-library"); QTRY_COMPARE_WITH_TIMEOUT(clipPaths(list).size(), 2, 5000);
        const auto open = [&](const QString& clip) -> QSlider* {
            emit list->openRequested(clip);
            if (!QTest::qWaitFor([&] { auto* width = window.findChild<QSpinBox*>("crop-width"); return width && width->isEnabled() && width->value() == 320 && window.findChild<QSlider*>("track-volume-1"); }, 5000)) return nullptr;
            QTest::qWait(50); return window.findChild<QSlider*>("track-volume-1");
        };
        auto* game = open(arc); QVERIFY(game); QCOMPARE(game->value(), 100); game->setValue(40);
        window.findChild<Segmented*>("editor-tabs")->setCurrentIndex(2); auto* keep = window.findChild<QPushButton*>("keep-mix"); QTRY_VERIFY(keep->isVisible()); QCOMPARE(keep->text(), QStringLiteral("Garder ces volumes pour ARC Raiders")); keep->click();
        AppConfig stored; QString error; QVERIFY(ConfigStore(configPath).load(stored, error));
        QCOMPARE(stored.gameMixes.value("ARC Raiders").value("jeu"), 0.4); QVERIFY(stored.defaultMix.isEmpty());
        // The clips of another game open as before; those of the game, with its levels.
        window.findChild<QPushButton*>("editor-back")->click(); auto* other = open(fc); QVERIFY(other); QCOMPARE(other->value(), 100);
        window.findChild<QPushButton*>("editor-back")->click(); auto* again = open(arc); QVERIFY(again); QCOMPARE(again->value(), 40);
        // The settings list it, and forgetting it brings the usual levels back.
        window.findChild<QPushButton*>("editor-back")->click(); window.setPage(MainWindow::Settings); window.findChild<QPushButton*>("settings-tab-1")->click();
        QTRY_VERIFY(window.findChild<QWidget*>("game-mix-0")); QVERIFY(window.findChild<QWidget*>("game-mixes")->isVisible());
        window.findChild<QPushButton*>("forget-game-mix-0")->click(); window.findChild<QPushButton*>("settings-save")->click();
        QVERIFY(ConfigStore(configPath).load(stored, error)); QVERIFY(stored.gameMixes.isEmpty());
        window.close();
    }
    void aWindowIsCapturedPixelForPixel() {
        // A window of the test itself: nothing of the screen of whoever runs the tests is read.
        QWidget target; target.setWindowTitle(QStringLiteral("Clipsapp, capture d'essai")); target.setAutoFillBackground(true);
        QPalette palette = target.palette(); palette.setColor(QPalette::Window, Qt::red); target.setPalette(palette); target.resize(300, 200); target.show(); QVERIFY(QTest::qWaitForWindowExposed(&target)); QTest::qWait(200);
        QString error; const auto image = captureScreenImage(QStringLiteral("window:%1|%2").arg(QCoreApplication::applicationFilePath().toCaseFolded(), target.windowTitle()), false, error);
        QVERIFY2(!image.isNull(), qPrintable(error));
        QVERIFY(image.width() >= qRound(300 * target.devicePixelRatioF())); QVERIFY(image.height() >= qRound(200 * target.devicePixelRatioF()));
        const auto middle = image.pixelColor(image.width() / 2, image.height() / 2); QVERIFY2(middle.red() > 200 && middle.green() < 60 && middle.blue() < 60, qPrintable(middle.name()));
    }
    void screenshotSettingsTakeAShortcutAndASoundOfTheirOwn() {
        QTemporaryDir directory; const auto configPath = directory.filePath("config"); QString error;
        { auto config = AppConfig::defaults(); config.libraryPath = directory.filePath("clips"); QVERIFY(ConfigStore(configPath).save(config, error)); }
        MainWindow window(configPath); window.setAttribute(Qt::WA_DontShowOnScreen); window.show(); window.setPage(MainWindow::Settings);
        auto* settings = window.findChild<SettingsPage*>(); settings->showTab(3); QCoreApplication::processEvents();
        auto* key = window.findChild<QKeySequenceEdit*>("screenshot-hotkey"); QVERIFY(key); QCOMPARE(key->keySequence(), QKeySequence(QStringLiteral("Ctrl+Alt+F11")));
        QVERIFY(window.findChild<QPushButton*>("screenshot-hotkey-change")->isVisible());
        auto* region = window.findChild<QKeySequenceEdit*>("region-hotkey"); QVERIFY(region);
        QCOMPARE(region->keySequence(),QKeySequence(Qt::Key_Print));
        region->setKeySequence(QKeySequence(QStringLiteral("Ctrl+Shift+Z")));
        settings->regionAvailability("Impr. écran est indisponible.");
        QVERIFY(window.findChild<QLabel*>("region-warning")->isVisible());
        settings->regionAvailability({});
        QVERIFY(window.findChild<QLabel*>("region-warning")->isHidden());
        key->setKeySequence(QKeySequence(QStringLiteral("Ctrl+Shift+S")));
        settings->showTab(2); QCoreApplication::processEvents();
        auto* sound = window.findChild<QComboBox*>("screenshot-sound-choice"); QVERIFY(sound && sound->isVisible()); QCOMPARE(sound->currentData().toString(), QString("Capture"));
        sound->setCurrentIndex(sound->findData("coin")); window.findChild<QSlider*>("screenshot-sound-volume")->setValue(70);
        window.findChild<QPushButton*>("settings-save")->click();
        AppConfig stored; QVERIFY(ConfigStore(configPath).load(stored, error));
        QCOMPARE(stored.regionHotkey,QString("Ctrl+Shift+Z"));
        QCOMPARE(stored.screenshotHotkey, QString("Ctrl+Shift+S")); QCOMPARE(stored.screenshotSoundId, QString("coin")); QCOMPARE(stored.screenshotSoundVolume, 70);
        // A shortcut can also be left out altogether: nothing is bound, the keycaps say so.
        settings->showTab(3); QCoreApplication::processEvents(); auto* clear = window.findChild<QPushButton*>("screenshot-hotkey-clear"); QVERIFY(clear && clear->isVisible());
        clear->click(); QVERIFY(key->keySequence().isEmpty()); QVERIFY(!clear->isVisible()); window.findChild<QPushButton*>("settings-save")->click();
        QVERIFY(ConfigStore(configPath).load(stored, error)); QVERIFY(stored.screenshotHotkey.isEmpty());
        window.findChild<QPushButton*>("replay-hotkey-clear")->click(); window.findChild<QPushButton*>("settings-save")->click();
        QVERIFY(ConfigStore(configPath).load(stored, error)); QVERIFY(stored.activeProfile()->replay.hotkey.isEmpty()); QVERIFY(stored.validationErrors().isEmpty());
        window.close();
    }
    void whatsNewShowsTheNotesOfTheInstalledVersionOverTheWindow() {
        const auto sample = QStringLiteral("## 0.8.3\r\n\r\n**Nouveautés**\r\n\r\n- **Screenshots** : un raccourci prend l'écran en qualité native.\r\n- **Démarrage automatique**, dans **Réglages → Général** :\r\n  - **Lancer Clipsapp** avec Windows.\r\n  - Replay automatique.\r\n\r\n**Corrections**\r\n\r\n- Le recadrage `Libre` refonctionne, voir [la page](https://example.com/a).\r\n");
        const auto sections = parseReleaseNotes(sample);
        QCOMPARE(sections.size(), 2); QCOMPARE(sections[0].title, QStringLiteral("Nouveautés")); QCOMPARE(sections[0].items.size(), 2);
        QCOMPARE(sections[0].items[0].lead, QStringLiteral("Screenshots")); QCOMPARE(sections[0].items[0].text, QStringLiteral("Un raccourci prend l'écran en qualité native."));
        QVERIFY(sections[0].items[1].lead.isEmpty()); QCOMPARE(sections[0].items[1].details, QStringList({QStringLiteral("**Lancer Clipsapp** avec Windows."), QStringLiteral("Replay automatique.")}));
        QCOMPARE(sections[1].title, QStringLiteral("Corrections")); QCOMPARE(sections[1].items.size(), 1);
        const auto html = inlineMarkdown(sections[1].items[0].text + QStringLiteral(" <b>"));
        QVERIFY(html.contains(QStringLiteral("Consolas"))); QVERIFY(html.contains(QStringLiteral("href=\"https://example.com/a\""))); QVERIFY(html.contains(QStringLiteral("&lt;b&gt;")));

        // In the window, over a library.
        QTemporaryDir directory; const auto library = directory.filePath("clips");
        for (const auto& [game, name] : std::initializer_list<std::pair<const char*, const char*>>{{"Nova Strike", "Clutch 1v3"}, {"Turbo Ball", "Arrêt décisif"}, {"Nova Strike", "Ace en défense"}}) {
            QVERIFY(QDir().mkpath(library + '/' + game)); QVERIFY(QFile::copy(m_source, QStringLiteral("%1/%2/%3.mp4").arg(library, QString::fromUtf8(game), QString::fromUtf8(name))));
        }
        ConfigStore store(directory.filePath("config")); auto config = AppConfig::defaults(); config.libraryPath = library; QString error; QVERIFY(store.save(config, error));
        MainWindow window(directory.filePath("config")); window.setAttribute(Qt::WA_DontShowOnScreen); window.show();
        auto* list = window.findChild<ClipListView*>("clip-library"); QTRY_COMPARE_WITH_TIMEOUT(clipPaths(list).size(), 3, 5000); QTest::qWait(1500);
        // The journal built into the program: newest first, the version in use among them, every version readable.
        const auto releases = bundledChangelog(); QVERIFY(releases.size() >= 4); QCOMPARE(releases.first().version, QStringLiteral(CLIPSAPP_VERSION)); QCOMPARE(releases.last().version, QStringLiteral("0.8.0"));
        for (const auto& release : releases) QVERIFY2(!parseReleaseNotes(release.notes).isEmpty(), qPrintable(release.version));
        // V1 uses short headlines and full sentences. Older releases end with a navigation hint.
        const auto v1=parseReleaseNotes(releases.first().notes);
        QCOMPARE(v1.size(),3);
        QCOMPARE(v1[0].title,QStringLiteral("Nouveautés")); QCOMPARE(v1[0].items.size(),12);
        QCOMPARE(v1[1].title,QStringLiteral("Améliorations")); QCOMPARE(v1[1].items.size(),14);
        QCOMPARE(v1[2].title,QStringLiteral("Corrections")); QCOMPARE(v1[2].items.size(),10);
        for (const auto& group:v1) {
            for (const auto& line:group.items) {
                QVERIFY(!line.lead.isEmpty()); QVERIFY(!line.text.isEmpty());
                QVERIFY(!line.text.contains("**")); QVERIFY(!line.text.startsWith(QStringLiteral("—")));
            }
        }
        QCOMPARE(v1[0].items[0].lead,QStringLiteral("Une nouvelle bibliothèque"));
        QVERIFY(v1[0].items[8].text.contains(QStringLiteral("GoFile")));
        QVERIFY(v1[0].items[8].text.contains(QStringLiteral("Catbox")));
        const auto previous=parseReleaseNotes(releases.at(1).notes).first();
        QCOMPARE(releases.at(1).version,QStringLiteral("0.8.5"));
        QCOMPARE(previous.items.first().where,QStringLiteral("Barre latérale → Compresseur"));
        QVERIFY(!previous.items.first().text.contains(QStringLiteral(" → ")));
        QCOMPARE(changelogReleases(sample).size(), 1); QCOMPARE(changelogReleases(sample).first().version, QStringLiteral("0.8.3"));
        auto* journal=window.findChild<JournalPage*>("whats-new");QVERIFY(journal);
        window.announceUpdated(QStringLiteral("0.8.2"));QTRY_VERIFY_WITH_TIMEOUT(journal->isVisible(),5000);
        QTest::qWait(400);QCOMPARE(journal->shown(),0);
        QVERIFY(journal->width()>=window.width()-100);
        QVERIFY(!window.findChild<QDialog*>("whats-new"));
        QVERIFY(window.grab().save(previewPath("whats-new.png")));
        auto* next=journal->findChild<QPushButton*>("notes-tab-0");QVERIFY(next);
        next->click();QTest::qWait(60);
        QVERIFY(window.grab().save(previewPath("whats-new-end.png")));
        journal->findChild<QPushButton*>("whats-new-close")->click();
        QVERIFY(!journal->isVisible());
        auto* version=window.findChild<QPushButton*>("app-version");
        QVERIFY(version->text().contains(QStringLiteral(CLIPSAPP_VERSION)));version->click();
        QTRY_VERIFY(journal->isVisible());QCOMPARE(journal->shown(),0);
        journal->findChild<QPushButton*>("release-0.8.0")->click();QCOMPARE(journal->shown(),releases.size()-1);
        journal->findChild<QPushButton*>("release-0.8.5")->click();QCOMPARE(journal->shown(),1);
        QTest::qWait(400);QVERIFY(window.grab().save(previewPath("whats-new-journal.png")));
        journal->findChild<QPushButton*>("journal-action")->click();QVERIFY(!journal->isVisible());
        window.close();
    }
    void screenshotsAreSeenFullScreenOneAfterTheOtherWithTheArrows() {
        QTemporaryDir directory; QStringList paths;
        for (const auto& [name, color] : std::initializer_list<std::pair<const char*, QColor>>{{"un.png", Qt::red}, {"deux.png", Qt::green}, {"trois.png", Qt::blue}}) {
            QImage picture(320, 180, QImage::Format_RGB32); picture.fill(color); const auto path = directory.filePath(name); QVERIFY(picture.save(path)); paths.append(path);
        }
        QWidget owner; owner.setAttribute(Qt::WA_DontShowOnScreen); owner.resize(800, 500); owner.show(); ImageViewer viewer(&owner); QSignalSpy closed(&viewer, &ImageViewer::closed);
        viewer.open(paths, 0); QCOMPARE(viewer.currentPath(), paths[0]); QCOMPARE(viewer.image().pixelColor(10, 10), QColor(Qt::red));
        // Inside the window it belongs to, covering it: no second window to share.
        QVERIFY(!viewer.isWindow()); QCOMPARE(viewer.window(), &owner); QCOMPARE(viewer.geometry(), owner.rect());
        QVERIFY(!viewer.findChild<QPushButton*>("image-viewer-previous")->isEnabled()); QVERIFY(viewer.findChild<QPushButton*>("image-viewer-next")->isEnabled());
        QTest::keyClick(&viewer, Qt::Key_Right); QCOMPARE(viewer.index(), 1); QCOMPARE(viewer.image().pixelColor(10, 10), QColor(Qt::green));
        QTest::keyClick(&viewer, Qt::Key_Right); QTest::keyClick(&viewer, Qt::Key_Right); QCOMPARE(viewer.index(), 2);
        QTest::keyClick(&viewer, Qt::Key_Left); QCOMPARE(viewer.index(), 1); QTest::keyClick(&viewer, Qt::Key_Home); QCOMPARE(viewer.index(), 0); QTest::keyClick(&viewer, Qt::Key_Left); QCOMPARE(viewer.index(), 0);
        QTest::keyClick(&viewer, Qt::Key_End); QCOMPARE(viewer.index(), 2); QCOMPARE(viewer.findChild<QLabel*>("image-viewer-count")->text(), QStringLiteral("3 sur 3"));
        QTest::qWait(50); QVERIFY(viewer.grab().save(previewPath("image-viewer.png")));
        QTest::keyClick(&viewer, Qt::Key_Escape); QCOMPARE(closed.size(), 1); QCOMPARE(closed.first().first().toString(), paths[2]); QVERIFY(viewer.isHidden());
        // From the list of screenshots: a picture is not played, it is seen larger, in the order of the list.
        LibraryPage page(nullptr, LibraryPage::Screenshots); QSignalSpy view(&page, &LibraryPage::viewRequested), open(&page, &LibraryPage::openRequested);
        QList<LibraryItem> items; for (const auto& path : paths) items.append({ClipEntry{path, QFileInfo(path).completeBaseName(), QStringLiteral("Jeu"), QStringLiteral("PNG"), 10, QDateTime::currentDateTime()}});
        page.setItems(items, 20000000); emit page.list()->actionRequested(ClipRowDelegate::Play, paths[1], {});
        QCOMPARE(view.size(), 1); QCOMPARE(view.first().at(0).toStringList().size(), 3); QCOMPARE(open.size(), 0);
    }
    void marksDrawnOnAScreenshotLandInTheFullPicture() {
        QTemporaryDir directory; const auto original = directory.filePath("vue.png");
        QImage picture(400, 200, QImage::Format_RGB32); picture.fill(Qt::white); QVERIFY(picture.save(original)); const auto before = digest(original);
        ScreenshotEditor editor; editor.setAttribute(Qt::WA_DontShowOnScreen); editor.resize(1100, 700); editor.show(); editor.openImage(original); QTest::qWait(50);
        auto* save = editor.findChild<QPushButton*>("screenshot-save"); QVERIFY(!save->isEnabled());
        // Choosing a tool turns to drawing; a frame is drawn across the middle of the picture, in red.
        editor.findChild<QPushButton*>("markup-tool-2")->click(); QCOMPARE(editor.findChild<Segmented*>("screenshot-mode")->currentIndex(), 1);
        auto* canvas = editor.findChild<VideoCanvas*>("screenshot-canvas"); auto* layer = editor.findChild<MarkupLayer*>(); QVERIFY(canvas); QVERIFY(layer);
        const auto area = canvas->imageArea(); const auto at = [&area](double x, double y) { return QPointF(area.x() + x * area.width() / 400, area.y() + y * area.height() / 200).toPoint(); };
        QTest::mousePress(layer, Qt::LeftButton, Qt::NoModifier, at(100, 50)); QTest::mouseMove(layer, at(200, 100)); QTest::mouseMove(layer, at(300, 150)); QTest::mouseRelease(layer, Qt::LeftButton, Qt::NoModifier, at(300, 150));
        QCOMPARE(editor.marks().size(), 1); QCOMPARE(editor.marks().first().kind, Mark::Rectangle); QVERIFY(save->isEnabled());
        QTest::qWait(50); QVERIFY(editor.grab().save(previewPath("screenshot-markup.png")));
        // Undone, then drawn again.
        editor.findChild<QPushButton*>("markup-undo")->click(); QVERIFY(editor.marks().isEmpty()); QVERIFY(!save->isEnabled());
        QTest::mousePress(layer, Qt::LeftButton, Qt::NoModifier, at(100, 50)); QTest::mouseMove(layer, at(300, 150)); QTest::mouseRelease(layer, Qt::LeftButton, Qt::NoModifier, at(300, 150));
        QSignalSpy saved(&editor, &ScreenshotEditor::saved); save->click(); QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 1, 5000);
        const QImage copy(saved.first().first().toString()); QCOMPARE(saved.first().first().toString(), directory.filePath("vue (annoté).png")); QCOMPARE(copy.size(), QSize(400, 200));
        const auto edge = copy.pixelColor(100, 100); QVERIFY2(edge.red() > 200 && edge.green() < 90, qPrintable(edge.name())); QCOMPARE(copy.pixelColor(200, 100), QColor(Qt::white)); QCOMPARE(copy.pixelColor(20, 20), QColor(Qt::white));
        QCOMPARE(digest(original), before); QVERIFY(editor.marks().isEmpty());
    }
    void widgetsAboveTheVideoFollowTheLayoutWhenItMoves() {
        // The editor's buttons over the image, raised above the video, while a banner appears above the canvas.
        QWidget top; top.setProperty("directVideo", true); top.resize(640, 420); auto* column = new QVBoxLayout(&top);
        auto* banner = new QLabel(QStringLiteral("Clip exporté")); banner->setFixedHeight(80); banner->hide(); column->addWidget(banner);
        auto* canvas = new QWidget; column->addWidget(canvas, 1); auto* overlay = new QPushButton(QStringLiteral("Résultat"), canvas); overlay->move(20, 20);
        top.show(); QVERIFY(QTest::qWaitForWindowExposed(&top)); VideoSurface::raiseAbove(overlay); QCoreApplication::processEvents();
        // Where Windows really shows it, against where the layout puts it, both in pixels of the window.
        const auto placed = [overlay, &top] { RECT rect{}; GetWindowRect(HWND(overlay->winId()), &rect); POINT origin{0, 0}; ClientToScreen(HWND(top.winId()), &origin); return QPoint(rect.left - origin.x, rect.top - origin.y); };
        const auto expected = [overlay] { return (QPointF(overlay->mapTo(overlay->window(), QPoint())) * overlay->devicePixelRatioF()).toPoint(); };
        QCOMPARE(placed(), expected());
        banner->show(); QTest::qWait(50);
        QCOMPARE(placed(), expected());
        banner->hide(); top.resize(720, 380); QTest::qWait(50);
        QCOMPARE(placed(), expected());
        // Placing its window does not move the widget in its own parent.
        QCOMPARE(overlay->pos(), QPoint(20, 20));
    }
    void savedClipSoundsAreDistinctAndFollowTheirVolume() {
        const auto sounds = clipSavedSounds(); QVERIFY(sounds.size() >= 6); QCOMPARE(sounds.first().id, QString("duo"));
        const auto peak = [](const QByteArray& wave) { int highest = 0; for (int at = 44; at + 1 < wave.size(); at += 2) highest = std::max(highest, std::abs(int(qFromLittleEndian<qint16>(wave.constData() + at)))); return highest; };
        QSet<QByteArray> different;
        for (const auto& sound : sounds) {
            const auto wave = clipSavedSoundWave(sound.id, 50);
            QVERIFY2(wave.startsWith("RIFF") && wave.mid(8, 8) == "WAVEfmt " && wave.size() > 44 + 2000, qPrintable(sound.id));
            // Every sound peaks at the level of the earlier one at 50 %, louder above, silent at 0.
            QVERIFY2(std::abs(peak(wave) - 4202) < 60, qPrintable(sound.id + QString::number(peak(wave))));
            QVERIFY(peak(clipSavedSoundWave(sound.id, 100)) > 3 * peak(wave)); QCOMPARE(peak(clipSavedSoundWave(sound.id, 0)), 0);
            different.insert(wave); QVERIFY(!sound.name.isEmpty());
        }
        QCOMPARE(different.size(), sounds.size());
        QCOMPARE(clipSavedSoundWave("inconnu", 50), clipSavedSoundWave("duo", 50));
    }
    void settingsKeepTheClipsFolderUnderSystemAndLetTheSoundBeChosen() {
        QTemporaryDir directory; const auto configPath = directory.filePath("config"); QString error;
        { auto config = AppConfig::defaults(); config.libraryPath = directory.filePath("clips"); QVERIFY(ConfigStore(configPath).save(config, error)); }
        MainWindow window(configPath); window.setAttribute(Qt::WA_DontShowOnScreen); window.show(); window.setPage(MainWindow::Settings);
        auto* tabs = window.findChild<QStackedWidget*>(); QVERIFY(tabs);
        const auto inTab = [&window](const char* name, int tab) { auto* widget = window.findChild<QWidget*>(name); auto* settings = window.findChild<SettingsPage*>(); settings->showTab(tab); QCoreApplication::processEvents(); return widget && widget->isVisible(); };
        // The local folder lives under System, sounds under Appearance.
        QVERIFY(inTab("libraryPath", 4)); QVERIFY(!inTab("libraryPath", 2)); QCOMPARE(window.findChild<QPushButton*>("settings-tab-2")->text(), QStringLiteral("Apparence"));
        // Each choice of a setting reads on its own line, its name in bold.
        const auto effort = window.findChild<QComboBox*>("effort")->toolTip(); QVERIFY(effort.contains("<b>Rapide</b>")); QVERIFY(effort.contains("<b>Soigné</b>"));
        QVERIFY(window.findChild<QComboBox*>("rate-control")->toolTip().contains("<b>Qualité&nbsp;constante</b>"));
        QVERIFY(!window.findChild<QWidget*>("fps")->toolTip().contains("<b>"));
        QToolTip::showText(QPoint(200, 200), effort); QWidget* tip = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((tip = [] { for (auto* widget : QApplication::topLevelWidgets()) if (widget->inherits("QTipLabel") && widget->isVisible()) return widget; return static_cast<QWidget*>(nullptr); }()), 2000);
        QVERIFY(tip->width() < 600); QVERIFY(tip->grab().save(previewPath("tooltip-effort.png"))); QToolTip::hideText();
        // Quick Sync is not offered any more.
        auto* encoder = window.findChild<QComboBox*>("encoder"); QVERIFY(encoder); QCOMPARE(encoder->findData("qsv"), -1); QVERIFY(encoder->findData("nvenc") >= 0); QVERIFY(encoder->findData("amf") >= 0);
        QVERIFY(inTab("clip-saved-sound-choice", 2));
        auto* sound = window.findChild<QComboBox*>("clip-saved-sound-choice"); auto* volume = window.findChild<QSlider*>("clip-saved-sound-volume"); auto* toggle = window.findChild<QCheckBox*>("clip-saved-sound");
        QVERIFY(window.findChild<QPushButton*>("clip-saved-sound-preview")); QCOMPARE(sound->count(), int(clipSavedSounds().size())); QCOMPARE(volume->value(), 50);
        sound->setCurrentIndex(sound->findData("chime")); volume->setValue(30); QVERIFY(!window.findChild<QWidget*>("savebar")->isHidden());
        // Without a sound, its choice and its level rest.
        toggle->setChecked(false); QVERIFY(!sound->isEnabled()); toggle->setChecked(true); QVERIFY(sound->isEnabled());
        QTest::qWait(50); QVERIFY(window.grab().save(previewPath("settings-general.png")));
        window.findChild<QPushButton*>("settings-save")->click();
        AppConfig stored; QVERIFY(ConfigStore(configPath).load(stored, error)); QCOMPARE(stored.clipSavedSoundId, QString("chime")); QCOMPARE(stored.clipSavedSoundVolume, 30);
        window.close();
    }
};
QTEST_MAIN(EditorTests)
#include "editor_tests.moc"
