#include "clip_player.h"
#include "core/i18n.h"
#include "clip_reader.h"
#include "audio_output.h"
#include "audio_tempo.h"
#include "platform/fine_wait.h"
#include <QMutexLocker>
#include <QFileInfo>
#include <QDateTime>
#include <optional>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
#include <vector>
namespace clipsapp {
float applyGain(float* stereo, int frames, float from, float to) {
    if (frames <= 0 || (from == 1.f && to == 1.f)) return to;
    const float step = (to - from) / float(frames); float gain = from;
    for (int frame = 0; frame < frames; ++frame) { gain += step; stereo[2 * frame] *= gain; stereo[2 * frame + 1] *= gain; }
    return to;
}
ClipPlayer::ClipPlayer(QObject* parent, bool audioEnabled) : QObject(parent), m_audioEnabled(audioEnabled) {
    m_timer.setInterval(16);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        emit changed(); const auto state = snapshot();
        if (!state.loading && !state.playing) m_timer.stop();
        if (m_sceneClock) m_timer.setInterval(state.playing ? 120 : 12);
    });
}
ClipPlayer::~ClipPlayer() { close(); }
PlayerSnapshot ClipPlayer::snapshot() const { QMutexLocker lock(&m_mutex); return m_snapshot; }
void ClipPlayer::setPresentation(QSize box, bool whole) {
    { QMutexLocker lock(&m_mutex); if (m_presentation == box && m_whole == whole) return; const bool live = !m_presentation.isEmpty() && !box.isEmpty() && m_snapshot.loaded; m_presentation = box; m_whole = whole; if (!live) return;
      // Another screen, another scale: the clip being shown is redrawn at the new size, where it is.
      ++m_revision; m_snapshot.loading = true; }
    m_wake.wakeAll(); if (m_sceneClock) m_timer.setInterval(12); m_timer.start();
}
void ClipPlayer::setFrameSink(std::function<void(const GpuFrame&)> sink) { QMutexLocker lock(&m_mutex); m_sink = std::move(sink); }
void ClipPlayer::stop() {
    { QMutexLocker lock(&m_mutex); m_stop = true; m_decodeCancel = true; m_snapshot = {}; m_edit = {}; m_playing = false; m_wake.wakeAll(); }
    m_timer.stop(); emit changed();
}
void ClipPlayer::close() {
    stop(); if (m_thread.joinable()) m_thread.join();
    // What the reading said while it ended is not kept for the next one.
    QMutexLocker lock(&m_mutex); m_snapshot = {};
}
void ClipPlayer::load(const QString& path, qint64 initialMs) {
    close(); bool presenting;
    { QMutexLocker lock(&m_mutex); m_stop = false; m_decodeCancel = false; m_snapshot.loading = true; m_step=0; m_requestedMs = std::max<qint64>(0,initialMs); m_seekSerial = 1; m_revision = m_preparation = 0; presenting = !m_presentation.isEmpty(); }
    // A presentation looks for its next image four times per display refresh; an editing preview once.
    m_timer.setTimerType(Qt::PreciseTimer); m_timer.setInterval(m_sceneClock ? 12 : presenting ? 4 : 16);
    m_ended = false; m_thread = std::thread([this, path] { run(path); m_ended = true; }); m_timer.start(); emit changed();
}
bool ClipPlayer::prepareResume() {
    QMutexLocker lock(&m_mutex);
    if (!m_snapshot.parked || !m_snapshot.loaded || m_stop || m_playing ||
        m_snapshot.loading || m_snapshot.positionMs>=m_edit.endMs-1) return false;
    m_snapshot.parked=false;
    m_preparation=++m_revision;
    m_wake.wakeOne();
    return true;
}
void ClipPlayer::setPlaying(bool playing) {
    { QMutexLocker lock(&m_mutex);
      if (!m_snapshot.loaded) return;
      if (playing && m_snapshot.positionMs >= m_edit.endMs - 1) { m_requestedMs = m_edit.startMs; ++m_seekSerial; m_snapshot.loading = true; }
      m_playing = playing; m_snapshot.loading = true; ++m_revision; }
    m_wake.wakeAll(); if (m_sceneClock) m_timer.setInterval(12); m_timer.start();
}
void ClipPlayer::setSpeed(double value) {
    if (value!=.5 && value!=1. && value!=1.5 && value!=2.) return;
    QMutexLocker lock(&m_mutex);
    if (m_speed==value) return;
    m_speed=value;
    if (!m_snapshot.loaded || !m_playing) return;
    ++m_revision; m_snapshot.loading=true;
    m_wake.wakeAll(); m_timer.start();
}
void ClipPlayer::step(int frames) {
    QMutexLocker lock(&m_mutex);
    if(!m_snapshot.loaded||!frames)return;
    if(!m_step)m_requestedMs=m_snapshot.positionMs;
    m_playing=false;m_step=std::clamp(m_step+frames,-120,120);
    ++m_seekSerial;++m_revision;m_snapshot.loading=true;m_decodeCancel=true;
    m_wake.wakeAll(); if (m_sceneClock) m_timer.setInterval(12); m_timer.start();
}
void ClipPlayer::seek(qint64 milliseconds) {
    {
        QMutexLocker lock(&m_mutex);
        if (!m_snapshot.loaded) return;
        const auto next=std::clamp(milliseconds,m_edit.startMs,std::max(m_edit.startMs,m_edit.endMs-1));
        // At high source resolutions a pointer event can arrive before the GPU
        // has handed back the image. Let a nearby forward decode finish instead
        // of continually cancelling work at the last packet.
        const bool follow=m_sceneClock && !m_playing && !m_step && m_snapshot.loading &&
                          next>=m_requestedMs && next-m_requestedMs<=100;
        m_step=0; m_requestedMs=next;
        m_snapshot.positionMs=next;
        ++m_seekSerial; ++m_revision; m_snapshot.loading=true;
        if (!follow) m_decodeCancel=true;
    }
    m_wake.wakeAll(); if (m_sceneClock) m_timer.setInterval(12); m_timer.start();
}
void ClipPlayer::setEdit(const ClipEdit& edit) {
    { QMutexLocker lock(&m_mutex);
      // A trim handle may move hundreds of times a second. The uncut
      // preview transport only needs a revision for an actual mix change.
      if (m_sceneClock && sameClipEdits(m_edit,edit)) return;
      m_edit = edit; ++m_revision;
      if (m_snapshot.loaded && (m_snapshot.positionMs < edit.startMs || m_snapshot.positionMs >= edit.endMs)) {
          m_step=0; m_requestedMs = edit.startMs; ++m_seekSerial; m_snapshot.loading = true;
      } }
    m_wake.wakeAll(); if (m_sceneClock) m_timer.setInterval(12); m_timer.start();
}
void ClipPlayer::run(QString path) {
    try {
        std::function<void(const GpuFrame&)> sink; { QMutexLocker lock(&m_mutex); sink = m_sink; }
        const bool hardware = !m_sceneClock || !qEnvironmentVariableIsSet("CLIPSAPP_NO_GPU_VIDEO");
        std::optional<ClipReader> decoder(std::in_place,path,hardware,false,bool(sink));
        const auto info=decoder->info();
        const bool canPark=m_sceneClock && m_pauseMs && !sink;
        const QFileInfo original(path);
        const auto fileSize=canPark?original.size():-1;
        const auto modified=canPark?original.lastModified():QDateTime{};
        QSize presentation; bool whole = false;
        { QMutexLocker lock(&m_mutex); m_snapshot.info = info; m_edit = defaultEdit(info); presentation = m_presentation; whole = m_whole; }
        const FineWait pause(!presentation.isEmpty());
        // The image due at a time: handed to the window when it stayed on the card, and only when it
        // changes; drawn from memory otherwise.
        GpuFrame handed; bool direct = false;
        const auto picture = [&](qint64 at) -> QImage {
            if (sink) { if (const auto frame = decoder->gpuFrameAt(at)) { direct = true; if (frame != handed) { handed = frame; sink(frame); } } if (direct) return {}; }
            return decoder->frameAt(at);
        };
        std::unique_ptr<AudioOutput> output;
        double speed = 1.;
        std::unique_ptr<AudioTempo> tempo;
        bool playing = false, prepared = false, anchored = false, forwardPreview = false, resumable=false;
        quint64 serial = 0;
        qint64 position = 0, base = 0, audioCursor = 0;
        double offset = 0; float gain = m_volume;
        // The output the sound plays on went away while the clip played: a headset unplugged, a device
        // disabled. The clip goes on, and its sound moves to the output Windows uses now.
        bool soundLost = false;
        auto wall = std::chrono::steady_clock::now();
        std::vector<float> mixed(960 * 2);
        // The audio device reports what it has played in steps of about 10 ms. Choosing images
        // with that clock makes 60 FPS stutter, so the position follows the steady clock, held
        // on the audio by a slowly corrected offset. Sound and picture stay together, images flow.
        const auto clock = [&] {
            const qint64 elapsed = base + qRound64(speed * std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now() - wall).count());
            if (!output) return elapsed;
            qint64 played = 0;
            try { played = output->playedFrames(); } catch (const std::exception&) { soundLost = true; return std::max(position, elapsed + qRound64(offset)); }
            if (played <= 0) return position;
            const double measured = double(base - elapsed) + played * speed / 48.;
            if (!anchored) { offset = measured; anchored = true; } else offset += (measured - offset) * 0.05;
            return std::max(position, elapsed + qRound64(offset));
        };
        while (!m_stop) {
            const bool reopened=!decoder;
            if (reopened) {
                // A library file may have been replaced while no handle was
                // open. Never resume the old edit against a different source.
                const QFileInfo current(path);
                if (current.size()!=fileSize || current.lastModified()!=modified)
                    throw std::runtime_error(trText("Le fichier a changé pendant la pause. Rouvrez le clip.").toStdString());
                decoder.emplace(path,hardware,false,false);
                if (m_stop) break;
            }
            auto& reader=*decoder;
            ClipEdit edit;
            double requestedSpeed;
            bool requestedPlaying, priming;
            quint64 requestedSerial, revision;
            qint64 requested;
            int steps;
            {
                QMutexLocker lock(&m_mutex);
                edit=m_edit;
                requestedSpeed=m_speed;
                requestedPlaying=m_playing;
                requestedSerial=m_seekSerial;
                requested=m_requestedMs;
                steps=m_step;
                revision=m_revision;
                priming=reopened && revision==m_preparation;
                if (!presentation.isEmpty() && !m_presentation.isEmpty()) {
                    presentation=m_presentation;
                    whole=m_whole;
                }
            }
            if (prepared && playing) position = clock();
            const bool audioSelectionChanged = reader.setAudioTracks(edit.tracks);
            FrameOutput frames;
            if (!presentation.isEmpty()) { frames.box = presentation; frames.fit = true; frames.scaleOnDevice=m_sceneClock; if (!whole && edit.crop.isValid() && edit.crop != QRect(QPoint(), info.size)) frames.crop = edit.crop; }
            const bool outputChanged = reader.setFrameOutput(frames);
            // A passage removed from the result is not played: reaching one, the clip goes on from where it ends.
            // Paused, the clip can be shown anywhere, inside such a passage too: that is how its ends are chosen.
            const auto past = [&edit](qint64 at) { for (const auto& cut : edit.cuts) if (at >= cut.fromMs && at < cut.toMs) return cut.toMs; return at; };
            const bool jump = requestedPlaying && requestedSerial == serial && past(position) != position;
            if (reopened || requestedSerial != serial || requestedPlaying != playing || audioSelectionChanged || outputChanged || jump || requestedSpeed!=speed) {
                if(requestedSerial!=serial){
                    position=requested;
                    if(steps) {
                        {QMutexLocker lock(&m_mutex);if(m_seekSerial!=requestedSerial||m_stop)continue;m_decodeCancel=false;}
                        forwardPreview=false;
                        position=reader.adjacentFrame(position,steps,m_decodeCancel);
                        if(m_decodeCancel||m_stop)continue;
                    }
                }
                if (requestedPlaying) position = past(position);
                position = std::clamp(position, edit.startMs, std::max(edit.startMs, edit.endMs - 1));
                speed=requestedSpeed; tempo.reset(); output.reset();
                const bool preview=m_sceneClock && !requestedPlaying && !steps && !sink;
                // A fresh paused read leaves the audio packets in the reader.
                // Resume that same frame without re-decoding from the keyframe.
                const bool resume=resumable && requestedPlaying && prepared && requestedSerial==serial &&
                    !jump && !audioSelectionChanged && !outputChanged && base==position;
                if (preview && forwardPreview && !outputChanged && !audioSelectionChanged) {
                    resumable=reader.movePreview(position);
                } else {
                    if (!resume) reader.seek(position);
                    resumable=preview;
                }
                forwardPreview=preview;
                prepared = false; anchored = false; serial = requestedSerial; playing = requestedPlaying;
                base = position; audioCursor = position * 48;
            }
            { QMutexLocker lock(&m_mutex); if (m_seekSerial != serial || m_stop) continue; m_decodeCancel = false; }
            // The image that is due goes out first: converting the next ones must not hold it back.
            if (prepared && playing) { const auto due = picture(position); QMutexLocker lock(&m_mutex); if (m_seekSerial == serial && !m_stop) { m_snapshot.image = due; m_snapshot.imageMs=reader.frameTime(); m_snapshot.positionMs = position; } }
            // Paused scrubbing needs one accurate image, without priming all
            // audio tracks or decoding another 150 ms of video. Quick keeps a
            // small number of full-size frames and no queue of GPU textures.
            const auto size = reader.frameSize(); const qint64 frameBytes = std::max<qint64>(1, qint64(size.width()) * size.height() * 4);
            // On the card an image is a surface of the decoder, of which only a few may wait: four ahead.
            const qint64 count = reader.direct() ? 4 : m_sceneClock
                ? std::clamp<qint64>(48LL*1024*1024/frameBytes,2,5)
                : std::clamp<qint64>(96LL*1024*1024/frameBytes,3,9);
            const qint64 ahead = std::min<qint64>(150,qint64(std::ceil(count*1000./std::max(1.,info.fps))));
            reader.readUntil(std::min(info.durationMs, position + (playing ? (speed==1.?150:280) : 1)), m_decodeCancel, !playing, playing ? std::min(info.durationMs, position + ahead) : -1, position);
            if (m_stop) break;
            if (m_decodeCancel) continue;
            if (!prepared) {
                if (playing && m_audioEnabled && !info.audio.isEmpty()) {
                    try {
                        if (speed!=1.) tempo=std::make_unique<AudioTempo>(speed);
                        output = std::make_unique<AudioOutput>();
                    }
                    catch (const std::exception& error) { QMutexLocker lock(&m_mutex); m_snapshot.warning = QString::fromUtf8(error.what()) + trText(" · aperçu sans son"); }
                }
                wall = std::chrono::steady_clock::now(); prepared = true;
            }
            if (playing && output && !soundLost) {
                try {
                    // The sound stops where the next removed passage starts: what follows it is read once the clip is there.
                    qint64 until = edit.endMs; for (const auto& cut : edit.cuts) if (cut.toMs * 48 > audioCursor) { until = std::min(until, cut.fromMs); break; }
                    for (int budget = 0; budget < 5 && output->writableFrames() >= 480 && (tempo || audioCursor < until * 48); ++budget) {
                        int count=0;
                        if (!tempo) {
                            count=int(std::min<qint64>(480,until*48-audioCursor));
                            reader.mix(audioCursor,count,edit.tracks,mixed.data());
                            audioCursor+=count;
                        } else {
                            // Prime only a few blocks and never consume samples beyond
                            // the next cut or beyond the range already decoded.
                            for (int attempt=0;attempt<10;++attempt) {
                                count=tempo->read(mixed.data(),480);
                                if (count!=0) break;
                                const auto limit=std::min(until,position+260)*48;
                                if (audioCursor>=limit && limit!=until*48) break;
                                const int input=int(std::clamp<qint64>(limit-audioCursor,0,960));
                                if (input>0) reader.mix(audioCursor,input,edit.tracks,mixed.data());
                                tempo->push(mixed.data(),input); audioCursor+=input;
                            }
                            if (!count) break;
                            if (count<0) { count=480; std::fill_n(mixed.data(),960,0.f); }
                        }
                        gain=applyGain(mixed.data(),count,gain,m_volume);
                        output->write(mixed.data(),count);
                    }
                } catch (const std::exception&) { soundLost = true; }
            }
            if (playing) position = clock();
            if (soundLost) {
                // The clock starts again from where the clip is, on the new output, or without one.
                soundLost = false; tempo.reset(); output.reset(); anchored = false; offset = 0; base = position; wall = std::chrono::steady_clock::now(); audioCursor = position * 48;
                if (playing) {
                    try {
                        if (speed!=1.) tempo=std::make_unique<AudioTempo>(speed);
                        output = std::make_unique<AudioOutput>();
                    }
                    catch (const std::exception& error) { QMutexLocker lock(&m_mutex); m_snapshot.warning = QString::fromUtf8(error.what()) + trText(" · aperçu sans son"); }
                }
            }
            if (position >= edit.endMs) {
                position = edit.endMs; playing = false; output.reset();
                QMutexLocker lock(&m_mutex);
                if (m_seekSerial == serial && m_playing == requestedPlaying) m_playing = false;
            }
            const auto image = picture(position);
            { QMutexLocker lock(&m_mutex);
              if (m_stop) continue;
              if (m_seekSerial!=serial) {
                  // Only the image may advance while a newer seek is pending.
                  // Never roll back the timecode or announce an obsolete frame
                  // as the result of a seek, edit, resize or frame step.
                  if (forwardPreview && !playing && !m_playing && !m_step && !m_decodeCancel &&
                      m_requestedMs>=position && m_requestedMs-position<=160 &&
                      m_revision-revision==m_seekSerial-serial && !image.isNull()) {
                      m_snapshot.image=image; m_snapshot.imageMs=reader.frameTime();
                      QMetaObject::invokeMethod(this,&ClipPlayer::changed,Qt::QueuedConnection);
                  }
                  continue;
              }
              if (!priming) {
                  m_snapshot.image=image; m_snapshot.imageMs=reader.frameTime(); m_snapshot.positionMs=position; m_step=0;
              }
              // An image made for a request already replaced (a new size, a new edit) is not the one awaited:
              // the player keeps watching until that one comes.
              m_snapshot.loaded = true; m_snapshot.loading = m_seekSerial != serial || m_playing != playing || m_revision != revision; m_snapshot.playing = playing; m_snapshot.direct = direct; }
            if (!playing) {
                if (m_sceneClock && !priming) QMetaObject::invokeMethod(this,&ClipPlayer::changed,Qt::QueuedConnection);
                QMutexLocker lock(&m_mutex);
                auto stillPaused=[&](unsigned ms) {
                    return canPark && !m_stop && m_revision==revision &&
                           !m_wake.wait(&m_mutex,ms) && !m_stop && m_revision==revision;
                };
                // Crossing the play icon without clicking must not keep the
                // decoder alive for another full pause. No recurring timer.
                const unsigned grace=priming?std::min(m_pauseMs,1750u):m_pauseMs;
                const unsigned settle=grace>3000?900:0;
                if (settle && stillPaused(settle)) {
                    // The decoded reference frames stay live for an instant
                    // resume, but the cached presentation surfaces can go.
                    lock.unlock();
                    reader.trimPreview();
                    lock.relock();
                }
                if (stillPaused(grace-settle)) {
                    // CPU images survive the codec, including the current GPU
                    // readback. Never block the GUI on an FFmpeg or D3D release.
                    lock.unlock();
                    output.reset(); tempo.reset(); decoder.reset();
                    resumable=false; forwardPreview=false; prepared=false; anchored=false;
                    lock.relock();
                    if (!m_stop && m_revision==revision) {
                        m_snapshot.parked=true;
                        QMetaObject::invokeMethod(this,&ClipPlayer::decoderReleased,Qt::QueuedConnection);
                    }
                }
                // Compare revisions under the same lock as seek/play. A user
                // action during teardown must not be lost or need a second click.
                while (!m_stop && m_revision==revision) m_wake.wait(&m_mutex);
                m_snapshot.parked=false;
            } else pause.wait(presentation.isEmpty() ? 5 : (m_sceneClock && info.fps<=120 ? 2 : 1));
        }
    } catch (const std::exception& error) {
        QMutexLocker lock(&m_mutex);
        if (!m_stop) {
            m_snapshot.error = QString::fromUtf8(error.what());
            m_snapshot.loaded = m_snapshot.loading = m_snapshot.playing = m_snapshot.parked = m_playing = false;
            // A speculative wake has no GUI timer to report a missing file.
            if (m_sceneClock) QMetaObject::invokeMethod(this,&ClipPlayer::changed,Qt::QueuedConnection);
        }
    }
}
}
