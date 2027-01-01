#include "clip_reader.h"
#include "core/i18n.h"
#include "gpu_preview.h"
#include "track_denoise.h"
#include <QElapsedTimer>
#include <QFileInfo>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <deque>
#include <map>
#include <stdexcept>
#include <thread>
#include <vector>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}
namespace clipsapp {
namespace {
void check(int code, const char* action) {
    // Stopped on purpose, wherever FFmpeg noticed it: not a fault of the clip.
    if (code == AVERROR_EXIT) throw ReadInterrupted((trText(action) + trText(" : interrompu")).toStdString());
    if (code < 0) { char text[AV_ERROR_MAX_STRING_SIZE]; av_strerror(code, text, sizeof(text)); throw std::runtime_error(trText(action).toStdString() + ": " + text); }
}
struct Decoder {
    AVCodecContext* context = nullptr;
    SwrContext* resampler = nullptr;
    AVPixelFormat hardwareFormat = AV_PIX_FMT_NONE;
    qint64 nextAudio = AV_NOPTS_VALUE;
    qint64 decodedMs = -1, endMs = 0;
    bool flushed = false, enabled = true;
    std::deque<AVPacket*> pending;
    void clearPackets() { for (auto* packet : pending) av_packet_free(&packet); pending.clear(); }
    ~Decoder() { clearPackets(); swr_free(&resampler); avcodec_free_context(&context); }
};
struct VideoFrame { qint64 ms; QImage image; };
struct Samples { qint64 start; std::vector<float> data; };
AVPixelFormat hardwareFormat(AVCodecContext* context, const AVPixelFormat* formats) {
    const auto expected = *static_cast<AVPixelFormat*>(context->opaque);
    for (auto* format = formats; *format != AV_PIX_FMT_NONE; ++format) if (*format == expected) return expected;
    return avcodec_default_get_format(context, formats);
}
}
struct ClipReader::Impl {
    ClipInfo info;
    AVFormatContext* file = nullptr;
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    AVFrame* cpu = av_frame_alloc();
    SwsContext* scaler = nullptr;
    SwsContext* fitScaler = nullptr;
    AVFrame* view = av_frame_alloc();
    AVFrame* target = av_frame_alloc();
    std::vector<std::unique_ptr<Decoder>> decoders;
    std::vector<std::deque<Samples>> audio;
    // The tracks whose noise is reduced are heard from their cleaned sound. One that is still being made is looked for again now and then.
    struct Cleaned { std::unique_ptr<DenoisedSound> sound; QElapsedTimer tried; };
    std::map<std::pair<int, int>, Cleaned> cleaned;
    const DenoisedSound* cleanedSound(const TrackEdit& track) {
        auto& kept = cleaned[{track.stream, int(track.denoise)}];
        if (!kept.sound && (!kept.tried.isValid() || kept.tried.elapsed() > 500)) {
            kept.tried.start(); auto sound = std::make_unique<DenoisedSound>();
            if (sound->open(denoisedTrackPath(info.path, track.stream, track.denoise))) kept.sound = std::move(sound);
        }
        return kept.sound.get();
    }
    std::deque<VideoFrame> video;
    std::vector<QImage> spare;
    QImage lastImage; qint64 lastImageMs = -1;
    void recycle(QImage&& image) { if (!image.isNull() && output.fit && spare.size() < 4) spare.push_back(std::move(image)); }
    // A small ordered window of presentation timestamps, filled only on frame steps.
    QVector<qint64> frameTimes;
    bool indexing = false;
    qint64 originUs = 0, readMs = -1, targetMs = 0, presentMs = -1;
    // While the clip plays, the time it is at keeps moving during a reading: it is followed on the clock.
    std::chrono::steady_clock::time_point presentSince; bool presentMoves = false;
    qint64 presentNow() const { return presentMs < 0 || !presentMoves ? presentMs : presentMs + std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - presentSince).count(); }
    qint64 pendingBytes = 0;
    qint64 previewStart = -1;
    bool eof = false, audioOnly = false, snapshot = false;
    Snapshot sampler;
    // Images kept on the card, a few only: each one holds a surface of the decoder.
    // The device a presentable reader decodes on, held while it decodes.
    std::shared_ptr<GpuVideo> gpu; bool presentable = false, direct = false; std::deque<std::pair<qint64, GpuFrame>> gpuVideo; GpuFrame lastGpu;
    FrameOutput output;
    GpuPreview devicePreview;
    bool scaled=false;
    QImage acquireImage(QSize size) {
        for (auto it=spare.begin();it!=spare.end();++it) if (it->size()==size && it->isDetached()) {
            auto result=std::move(*it);
            spare.erase(it);
            return result;
        }
        QImage pixels(size,QImage::Format_RGB32);
        if (pixels.isNull()) throw std::bad_alloc();
        return pixels;
    }
    void queueImage(qint64 ms,QImage pixels) {
        const auto limit=size_t(std::clamp<qint64>(128LL*1024*1024/std::max<qint64>(1,pixels.sizeInBytes()),3,24));
        video.push_back({ms,std::move(pixels)});
        while (video.size()>limit) { recycle(std::move(video.front().image)); video.pop_front(); }
    }
    QSize outputSize(QSize region) const {
        if (!output.fit) return region.width() <= output.box.width() && region.height() <= output.box.height() ? region : region.scaled(output.box, Qt::KeepAspectRatio).expandedTo({2, 2});
        return region.scaled(output.box, Qt::KeepAspectRatio).expandedTo({2, 2});
    }
    // An interrupted reading leaves its error in the file's input, where a later reading would find it
    // again and take it for a broken clip.
    void clearInterruption() { if (file && file->pb && file->pb->error == AVERROR_EXIT) { file->pb->error = 0; file->pb->eof_reached = 0; } }
    ~Impl() {
        decoders.clear(); sws_freeContext(scaler); sws_freeContext(fitScaler); av_frame_free(&view); av_frame_free(&target); av_frame_free(&frame); av_frame_free(&cpu); av_packet_free(&packet); avformat_close_input(&file);
    }
    void open(const QString& path, bool hardware) {
        const QFileInfo source(path);
        if (!source.isFile()) throw std::runtime_error(trText("Le clip n'est plus disponible.").toStdString());
        info.path = source.absoluteFilePath();
        file = avformat_alloc_context(); if (!file || !packet || !frame || !cpu) throw std::bad_alloc();
        // Local files only. Stop between packets below: interrupting an MP4
        // read inside av_read_frame can hand the decoder half a NAL unit and
        // report a perfectly healthy recording as broken while scrubbing.
        AVDictionary* options = nullptr; av_dict_set(&options, "protocol_whitelist", "file", 0);
        const int opened = avformat_open_input(&file, info.path.toUtf8().constData(), nullptr, &options); av_dict_free(&options); check(opened, "Ouverture du clip");
        check(avformat_find_stream_info(file, nullptr), "Lecture des pistes");
        info.videoStream = av_find_best_stream(file, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0); check(info.videoStream, "Piste vidéo absente");
        originUs = file->start_time == AV_NOPTS_VALUE ? 0 : file->start_time;
        info.durationMs = file->duration == AV_NOPTS_VALUE ? 0 : file->duration / 1000;
        auto* stream = file->streams[info.videoStream]; info.size = {stream->codecpar->width, stream->codecpar->height};
        info.videoBitrate = stream->codecpar->bit_rate;
        info.videoCodec = QString::fromUtf8(avcodec_get_name(stream->codecpar->codec_id));
        info.browserAvc = stream->codecpar->codec_id == AV_CODEC_ID_H264 &&
            (stream->codecpar->format == AV_PIX_FMT_YUV420P || stream->codecpar->format == AV_PIX_FMT_YUVJ420P);
        if (const auto* comment = av_dict_get(file->metadata, "comment", nullptr, 0)) { info.mixed = strstr(comment->value, mixedMark) != nullptr; info.compressed = strstr(comment->value, compressedMark) != nullptr; }
        const auto rate = av_guess_frame_rate(file, stream, nullptr); if (rate.den && rate.num) info.fps = av_q2d(rate);
        if (info.durationMs <= 0 && stream->duration != AV_NOPTS_VALUE) info.durationMs = av_rescale_q(stream->duration, stream->time_base, {1, 1000});
        if (info.durationMs <= 0 || info.size.width() < 2 || info.size.height() < 2) throw std::runtime_error(trText("Durée ou dimensions du clip invalides.").toStdString());
        // The index dates its entries where they are decoded. A seek reads the time a picture is shown and
        // moves it back by the delay of the reordered pictures, the gap between the start of the stream and
        // its first entry: the same gap brings each picture back to when it is shown, where a copy starts on it.
        if (const int entries = avformat_index_get_entries_count(stream); !snapshot && entries > 0) {
            const auto* first = avformat_index_get_entry(stream, 0);
            const qint64 shift = stream->start_time != AV_NOPTS_VALUE && first->timestamp != AV_NOPTS_VALUE ? std::max<qint64>(0, stream->start_time - first->timestamp) : 0;
            // The weight of each span of two seconds (one group of pictures of a clip of the replay), the last one
            // only when it is whole.
            std::vector<qint64> spans; qint64 lastMs = 0;
            for (int at = 0; at < entries; ++at) {
                const auto* entry = avformat_index_get_entry(stream, at);
                if ((entry->flags & AVINDEX_KEYFRAME) && !(entry->flags & AVINDEX_DISCARD_FRAME) && entry->timestamp != AV_NOPTS_VALUE)
                    info.keyframesUs.append(av_rescale_q(entry->timestamp + shift, stream->time_base, {1, 1000000}) - originUs);
                if (entry->timestamp == AV_NOPTS_VALUE || first->timestamp == AV_NOPTS_VALUE || entry->size <= 0) continue;
                lastMs = std::max<qint64>(lastMs, av_rescale_q(entry->timestamp - first->timestamp, stream->time_base, {1, 1000}));
                const size_t span = size_t(std::clamp<qint64>(lastMs / 2000, 0, 100000)); if (spans.size() <= span) spans.resize(span + 1); spans[span] += entry->size;
            }
            for (size_t span = 0; span < spans.size(); ++span) if (span + 1 < spans.size() || lastMs % 2000 >= 1900) info.videoPeakBitrate = std::max(info.videoPeakBitrate, spans[span] * 4);
        }
        if (file->nb_streams > 128) throw std::runtime_error(trText("Ce fichier contient trop de pistes.").toStdString());
        decoders.resize(file->nb_streams); audio.resize(file->nb_streams);
        // The graphics card spares the processor, but each image must then be copied back to memory, and a
        // game that keeps the card busy makes that copy wait: a clip faster than 60 images per second
        // falls to a third of its pace. A processor with cores to spare decodes it steadily by itself.
        // None of this concerns images that stay on the card: nothing is copied back.
        if (presentable) gpu = GpuVideo::acquire();
        auto* shared = gpu.get();
        const unsigned cores = std::thread::hardware_concurrency(); const bool spare = !shared && info.fps > 61 && cores >= 12;
        for (unsigned index = 0; index < file->nb_streams; ++index) {
            auto* input = file->streams[index]; const bool isVideo = int(index) == info.videoStream;
            if (isVideo && audioOnly) continue;
            if (!isVideo && (input->codecpar->codec_type != AVMEDIA_TYPE_AUDIO || info.audio.size() >= 16)) continue;
            if (!isVideo) {
                const auto* title = av_dict_get(input->metadata, "handler_name", nullptr, 0);
                if (!title || !strcmp(title->value, "SoundHandler")) title = av_dict_get(input->metadata, "title", nullptr, 0);
                if (!title) title = av_dict_get(input->metadata, "name", nullptr, 0);
                info.audio.append({int(index), title ? QString::fromUtf8(title->value) : trText("Piste %1").arg(info.audio.size() + 1), QString::fromUtf8(avcodec_get_name(input->codecpar->codec_id))});
                if (snapshot) continue;
            }
            const auto* codec = avcodec_find_decoder(input->codecpar->codec_id); if (!codec) throw std::runtime_error(trText("Codec de lecture indisponible.").toStdString());
            auto decoder = std::make_unique<Decoder>(); decoder->context = avcodec_alloc_context3(codec); if (!decoder->context) throw std::bad_alloc();
            auto* context = decoder->context; check(avcodec_parameters_to_context(context, input->codecpar), "Paramètres du décodeur");
            context->pkt_timebase = input->time_base; context->thread_count = snapshot ? 1 : isVideo && (spare || !hardware) ? int(std::clamp(cores / 2, 2u, 8u)) : 2;
            decoder->endMs = input->duration == AV_NOPTS_VALUE ? info.durationMs : av_rescale_q(input->duration, input->time_base, {1, 1000}) + (input->start_time == AV_NOPTS_VALUE ? 0 : av_rescale_q(input->start_time, input->time_base, {1, 1000})) - originUs / 1000;
            if (isVideo && hardware && !spare) {
#ifdef Q_OS_WIN
                constexpr auto deviceType = AV_HWDEVICE_TYPE_D3D11VA;
#else
                constexpr auto deviceType = AV_HWDEVICE_TYPE_CUDA;
#endif
                for (int configIndex = 0; const auto* config = avcodec_get_hw_config(codec, configIndex); ++configIndex) {
                    if (config->device_type != deviceType || !(config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX)) continue;
                    // A presentable reader decodes on the device its window draws with, and lets a few
                    // more surfaces than the decoder needs be held: those waiting for their turn on screen.
                    if (shared) { context->hw_device_ctx = av_buffer_ref(shared->decodingDevice()); context->extra_hw_frames = 10; direct = context->hw_device_ctx != nullptr; }
                    if (context->hw_device_ctx || av_hwdevice_ctx_create(&context->hw_device_ctx, deviceType, nullptr, nullptr, 0) >= 0) {
                        if (!shared) devicePreview.attachPrivateDevice(context->hw_device_ctx);
                        decoder->hardwareFormat = config->pix_fmt; context->opaque = &decoder->hardwareFormat; context->get_format = hardwareFormat;
                        info.decoder = QString::fromUtf8(av_hwdevice_get_type_name(deviceType));
                    }
                    break;
                }
            }
            check(avcodec_open2(context, codec, nullptr), "Initialisation du décodeur");
            decoders[index] = std::move(decoder);
        }
        if (info.decoder.isEmpty()) info.decoder = trText("Logiciel");
        // The tracks an export already rid of their noise: it is not reduced twice.
        if (const auto* comment = av_dict_get(file->metadata, "comment", nullptr, 0)) if (const char* ranks = strstr(comment->value, denoisedMark))
            for (const auto& rank : QString::fromUtf8(ranks + strlen(denoisedMark)).split(QLatin1Char(','))) { bool number = false; const int at = rank.trimmed().toInt(&number); if (number && at >= 0 && at < info.audio.size()) info.audio[at].denoised = true; }
    }
    void receive(int index) {
        auto& decoder = *decoders[size_t(index)]; auto* stream = file->streams[index];
        int result;
        while ((result = avcodec_receive_frame(decoder.context, frame)) >= 0) {
            const qint64 pts = frame->best_effort_timestamp;
            if (index == info.videoStream) {
                const qint64 ms = pts == AV_NOPTS_VALUE ? std::max<qint64>(0, readMs) : av_rescale_q(pts, stream->time_base, {1, 1000}) - originUs / 1000;
                const qint64 duration = frame->duration > 0 ? av_rescale_q(frame->duration, stream->time_base, {1, 1000}) : qint64(std::ceil(1000.0 / info.fps));
                decoder.decodedMs = std::max(decoder.decodedMs, ms + std::max<qint64>(1, duration));
                if (indexing) {
                    if (frameTimes.isEmpty() || frameTimes.back()<ms) frameTimes.append(ms);
                    av_frame_unref(frame);
                    continue;
                }
                // An image whose time has passed is not converted: at 144 images per second, the work of one
                // that nobody will see is what makes the next ones late, and the picture falls further behind.
                // A long VFR frame can start more than one nominal frame before
                // the seek target and still cover it. Use the same exclusive
                // end as decodedMs so readUntil never stops on a discarded frame.
                const qint64 end = ms + std::max<qint64>(1, duration);
                const qint64 present = presentNow();
                const bool wanted = end > targetMs && (present < 0 || end > present);
                // Decoded on the device of the window, the image waits there for its turn, as it is.
                // The decoder may still fall back to memory for a clip the card cannot read: such
                // an image takes the other way, below.
                if (direct && frame->format != AV_PIX_FMT_D3D11) direct = false;
                if (direct) {
                    if (wanted) { if (auto* kept = av_frame_clone(frame)) gpuVideo.emplace_back(ms, GpuFrame(kept, [](AVFrame* held) { av_frame_free(&held); })); while (gpuVideo.size() > 6) gpuVideo.pop_front(); }
                } else if (wanted || (snapshot && sampler.wants && sampler.keep && sampler.wants(ms))) {
                    scaled=false;
                    if (output.scaleOnDevice && !gpu && frame->hw_frames_ctx) {
                        const QRect whole(0,0,frame->width,frame->height);
                        const auto source=output.crop.isValid()?output.crop.intersected(whole):whole;
                        const QSize extent=outputSize(source.size());
                        if (source.width()>0 && source.height()>0 && extent.width()*4<=source.width()*3 &&
                            ((source.x()|source.y()|source.width()|source.height())&1)==0) {
                            auto pixels=acquireImage(extent);
                            if (devicePreview.scale(frame,source,pixels)) {
                                queueImage(ms,std::move(pixels));
                                scaled=true;
                                av_frame_unref(frame);
                                continue;
                            }
                            recycle(std::move(pixels));
                        }
                    }
                    AVFrame* image = frame;
                    if (frame->hw_frames_ctx) {
                        // The memory that receives the GPU picture is kept from one image to the next:
                        // allocating a dozen megabytes sixty times per second costs more than filling them.
                        const auto software = reinterpret_cast<AVHWFramesContext*>(frame->hw_frames_ctx->data)->sw_format;
                        if (cpu->buf[0] && (cpu->width != frame->width || cpu->height != frame->height || cpu->format != software || !av_frame_is_writable(cpu))) av_frame_unref(cpu);
                        if (!cpu->buf[0]) { cpu->format = software; cpu->width = frame->width; cpu->height = frame->height; if (av_frame_get_buffer(cpu, 0) < 0) av_frame_unref(cpu); }
                        if (av_hwframe_transfer_data(cpu, frame, 0) < 0) { av_frame_unref(cpu); check(av_hwframe_transfer_data(cpu, frame, 0), "Lecture de l'image GPU"); }
                        cpu->colorspace = frame->colorspace; cpu->color_range = frame->color_range; image = cpu;
                    }
                    // A cropped presentation reads its region in place: each plane starts at the region's corner.
                    const auto* layout = av_pix_fmt_desc_get(AVPixelFormat(image->format));
                    QRect region(0, 0, image->width, image->height);
                    if (output.crop.isValid() && layout && !(layout->flags & (AV_PIX_FMT_FLAG_PAL | AV_PIX_FMT_FLAG_BITSTREAM | AV_PIX_FMT_FLAG_HWACCEL))) {
                        const auto wanted = output.crop.intersected(region);
                        const QRect even(wanted.x() & ~1, wanted.y() & ~1, wanted.width() & ~1, wanted.height() & ~1);
                        if (even.width() >= 2 && even.height() >= 2) region = even;
                    }
                    const uint8_t* planes[4]{}; int planeStrides[4]{};
                    for (int plane = 0; plane < 4 && image->data[plane]; ++plane) {
                        const bool chroma = layout && layout->nb_components >= 3 && !(layout->flags & AV_PIX_FMT_FLAG_RGB) && (plane == 1 || plane == 2);
                        int step = 1; if (layout) for (int component = 0; component < layout->nb_components; ++component) if (layout->comp[component].plane == plane) step = layout->comp[component].step;
                        planes[plane] = image->data[plane] + (region.y() >> (chroma ? layout->log2_chroma_h : 0)) * image->linesize[plane] + (region.x() >> (chroma ? layout->log2_chroma_w : 0)) * step;
                        planeStrides[plane] = image->linesize[plane];
                    }
                    const QSize preview = outputSize(region.size());
                    // Opaque pixels: drawn unscaled, such an image is copied to the window as it is.
                    // Likewise for the images handed out: one that nobody shows any more is written over.
                    auto pixels=acquireImage(preview);
                    const bool resized = preview != region.size(), hd = image->colorspace == AVCOL_SPC_BT709;
                    // A screen-sized image is several times the work of a preview: its conversion is shared
                    // between a few threads. Should that path refuse the frame, the single-threaded one takes over.
                    bool converted = false;
                    if (output.fit && view && target) {
                        if (!fitScaler && (fitScaler = sws_alloc_context())) fitScaler->threads = int(std::clamp(std::thread::hardware_concurrency() / 2, 2u, 8u));
                        av_frame_unref(view); av_frame_unref(target);
                        if (fitScaler && av_frame_ref(view, image) >= 0) {
                            fitScaler->flags = resized ? SWS_BILINEAR : SWS_FAST_BILINEAR;
                            for (int plane = 0; plane < 4; ++plane) view->data[plane] = const_cast<uint8_t*>(planes[plane]);
                            view->width = region.width(); view->height = region.height();
                            view->colorspace = hd ? AVCOL_SPC_BT709 : AVCOL_SPC_SMPTE170M; if (view->color_range == AVCOL_RANGE_UNSPECIFIED) view->color_range = AVCOL_RANGE_MPEG;
                            target->format = AV_PIX_FMT_BGRA; target->width = preview.width(); target->height = preview.height();
                            target->data[0] = pixels.bits(); target->linesize[0] = int(pixels.bytesPerLine()); target->colorspace = AVCOL_SPC_RGB; target->color_range = AVCOL_RANGE_JPEG;
                            target->buf[0] = av_buffer_create(pixels.bits(), size_t(pixels.sizeInBytes()), [](void*, uint8_t*) {}, nullptr, 0);
                            converted = target->buf[0] && sws_scale_frame(fitScaler, target, view) >= 0;
                        }
                        av_frame_unref(view); av_frame_unref(target);
                    }
                    if (!converted) {
                        scaler = sws_getCachedContext(scaler, region.width(), region.height(), AVPixelFormat(image->format), preview.width(), preview.height(), AV_PIX_FMT_BGRA, output.fit && resized ? SWS_BILINEAR : SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
                        if (!scaler) throw std::bad_alloc();
                        const auto* coefficients = sws_getCoefficients(hd ? SWS_CS_ITU709 : SWS_CS_DEFAULT);
                        sws_setColorspaceDetails(scaler, coefficients, image->color_range == AVCOL_RANGE_JPEG, coefficients, 1, 0, 1 << 16, 1 << 16);
                        uint8_t* data[]{pixels.bits(), nullptr, nullptr, nullptr}; const int strides[]{int(pixels.bytesPerLine()), 0, 0, 0};
                        check(sws_scale(scaler, planes, planeStrides, 0, region.height(), data, strides), "Conversion de l'aperçu");
                    }
                    if (wanted) queueImage(ms,std::move(pixels));
                    else sampler.keep(ms,pixels);
                }
            } else {
                const qint64 delay = decoder.resampler ? swr_get_delay(decoder.resampler, 48000) : 0;
                qint64 start = pts == AV_NOPTS_VALUE ? (decoder.nextAudio == AV_NOPTS_VALUE ? targetMs * 48 : decoder.nextAudio) : av_rescale_q(pts, stream->time_base, {1, 48000}) - originUs * 48 / 1000 - delay;
                // Decoded sound is one continuous signal, whatever the file says of each block: some
                // recorders stamp their packets with the time they arrived, a few milliseconds early or
                // late. Placed at those times the blocks overlap or leave holes, and the sound crackles.
                // Only a real break, a tenth of a second as for the export, moves the sound in time.
                if (decoder.nextAudio != AV_NOPTS_VALUE && std::abs(start - decoder.nextAudio) <= 4800) start = decoder.nextAudio;
                if (!decoder.resampler) {
                    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
                    check(swr_alloc_set_opts2(&decoder.resampler, &stereo, AV_SAMPLE_FMT_FLT, 48000, &frame->ch_layout, AVSampleFormat(frame->format), frame->sample_rate, 0, nullptr), "Format audio de lecture");
                    if (frame->ch_layout.nb_channels == 1) { const double matrix[]{1, 1}; check(swr_set_matrix(decoder.resampler, matrix, 1), "Lecture du micro mono"); }
                    check(swr_init(decoder.resampler), "Conversion des pistes audio");
                }
                const int capacity = swr_get_out_samples(decoder.resampler, frame->nb_samples); check(capacity, "Taille audio");
                Samples samples{start, std::vector<float>(size_t(capacity) * 2)}; uint8_t* destination = reinterpret_cast<uint8_t*>(samples.data.data());
                const int count = swr_convert(decoder.resampler, &destination, capacity, const_cast<const uint8_t**>(frame->extended_data), frame->nb_samples); check(count, "Décodage audio");
                samples.data.resize(size_t(count) * 2); decoder.nextAudio = start + count;
                decoder.decodedMs = decoder.nextAudio / 48;
                if (start + count > targetMs * 48) audio[size_t(index)].push_back(std::move(samples));
                while (audio[size_t(index)].size() > 100) audio[size_t(index)].pop_front();
            }
            av_frame_unref(frame);
        }
        if (result != AVERROR(EAGAIN) && result != AVERROR_EOF) check(result, "Décodage du clip");
    }
};
ClipReader::ClipReader(const QString& path, bool hardware, bool audioOnly, bool presentable) : m_impl(std::make_unique<Impl>()) { m_impl->audioOnly = audioOnly; m_impl->presentable = presentable && hardware && !audioOnly; m_impl->open(path, hardware); }
ClipReader::ClipReader(const QString& path, Snapshot observer) : m_impl(std::make_unique<Impl>()) {
    m_impl->snapshot = true;
    m_impl->sampler=std::move(observer);
    m_impl->open(path, false);
}
bool ClipReader::direct() const { return m_impl->direct; }
GpuFrame ClipReader::gpuFrameAt(qint64 positionMs) {
    auto& reader = *m_impl;
    while (!reader.gpuVideo.empty() && (reader.gpuVideo.front().first <= positionMs || !reader.lastGpu)) { reader.lastGpu = std::move(reader.gpuVideo.front().second); reader.gpuVideo.pop_front(); }
    return reader.lastGpu;
}
ClipReader::~ClipReader() = default;
ClipInfo ClipReader::info() const { return m_impl->info; }
void ClipReader::trimPreview() {
    auto& reader=*m_impl;
    reader.spare.clear();
    const int stream=reader.info.videoStream;
    if (reader.gpu || stream<0 || size_t(stream)>=reader.decoders.size()) return;
    const auto& decoder=reader.decoders[size_t(stream)];
    if (decoder && decoder->context) reader.devicePreview.trim(decoder->context->hw_device_ctx);
}
bool ClipReader::setAudioTracks(const QList<TrackEdit>& tracks) {
    auto& reader = *m_impl; bool changed = false;
    for (const auto& audio : reader.info.audio) {
        auto& decoder = reader.decoders[size_t(audio.stream)];
        const bool enabled = std::any_of(tracks.cbegin(), tracks.cend(), [&](const auto& track) { return track.stream == audio.stream; });
        if (decoder->enabled == enabled) continue;
        changed = true; decoder->enabled = enabled;
        for (const auto* packet : decoder->pending) reader.pendingBytes -= packet->size;
        decoder->clearPackets(); reader.audio[size_t(audio.stream)].clear();
        avcodec_flush_buffers(decoder->context); swr_free(&decoder->resampler);
        decoder->nextAudio = AV_NOPTS_VALUE; decoder->decodedMs = -1; decoder->flushed = false;
    }
    if (changed) reader.previewStart=-1;
    return changed;
}
qint64 ClipReader::adjacentFrame(qint64 positionMs,int delta,const std::atomic_bool& stop) {
    auto& reader=*m_impl;
    auto& stamps=reader.frameTimes;
    auto index=[&]{return int(std::upper_bound(stamps.cbegin(),stamps.cend(),positionMs)-stamps.cbegin())-1;};
    const int step=std::clamp(delta,-120,120);
    const int at=index();
    if(at>=0 && at+1<stamps.size() && at+step>=0 && at+step<stamps.size())return stamps[at+step];
    // Use decoded PTS, including reordered B frames and variable frame rates. No RGB conversion.
    const qint64 margin=std::max<qint64>(250,qRound64((std::abs(step)+3)*1000./std::max(1.,reader.info.fps)));
    const qint64 begin=std::max<qint64>(0,positionMs-margin);
    seek(begin); stamps.clear(); reader.indexing=true;
    try {
        qint64 end=std::min(reader.info.durationMs,positionMs+margin);
        for(int pass=0;pass<6&&!stop;++pass) {
            readUntil(end,stop,true);
            if(end>=reader.info.durationMs || index()+std::max(1,step)<stamps.size())break;
            end=std::min(reader.info.durationMs,end+margin*(1LL<<pass));
        }
    } catch(...) {reader.indexing=false;throw;}
    reader.indexing=false;
    if(stop||stamps.isEmpty()){stamps.clear();return positionMs;}
    return stamps[std::clamp(index()+step,0,int(stamps.size())-1)];
}
bool ClipReader::movePreview(qint64 ms) {
    auto& reader=*m_impl;
    const auto distance=ms-reader.targetMs;
    if (distance<0 || distance>300 || reader.eof || reader.direct || reader.indexing) {
        seek(ms);
        return true;
    }
    // A short forward scrub can keep both the current video decoder and
    // the compressed sound. The mixer will start at the requested sample.
    // Drop old packets on longer drags so a long clip cannot accumulate
    // unbounded audio, nor demand seconds of audio decoding on resume.
    reader.targetMs=ms;
    if (reader.info.audio.isEmpty()) return true;
    if (reader.previewStart>=0 && ms-reader.previewStart<=1500 && reader.pendingBytes<=1024*1024 &&
        std::all_of(reader.info.audio.cbegin(),reader.info.audio.cend(),[&](const auto& track) {
            const auto& decoder=reader.decoders[size_t(track.stream)];
            return !decoder || decoder->pending.size()<=256;
        })) return true;
    reader.previewStart=-1;
    for (const auto& track:reader.info.audio) {
        auto* audio=reader.decoders[size_t(track.stream)].get();
        if (!audio) continue;
        for (const auto* packet:audio->pending) reader.pendingBytes-=packet->size;
        audio->clearPackets();
    }
    return false;
}
void ClipReader::seek(qint64 ms) {
    auto& reader = *m_impl; const qint64 timestamp = ms * 1000 + reader.originUs;
    // A seek is never cut short: the flag that interrupts a reading may already be raised for the next
    // request, and a seek stopped halfway would leave the file nowhere. A reading that was interrupted
    // leaves its mark on the file too; the seek starts from a clean one.
    reader.clearInterruption();
    check(avformat_seek_file(reader.file, -1, INT64_MIN, timestamp, timestamp, 0), "Déplacement dans le clip");
    for (auto& decoder : reader.decoders) if (decoder) { avcodec_flush_buffers(decoder->context); swr_free(&decoder->resampler); decoder->nextAudio = AV_NOPTS_VALUE; decoder->decodedMs = -1; decoder->flushed = false; decoder->clearPackets(); }
    reader.pendingBytes = 0;
    for (auto& queue : reader.audio) queue.clear();
    reader.video.clear(); reader.lastImage = {}; reader.lastImageMs = -1; reader.gpuVideo.clear(); reader.lastGpu.reset();
    reader.readMs = -1; reader.targetMs = reader.previewStart = ms; reader.eof = false; av_packet_unref(reader.packet);
}
bool ClipReader::setFrameOutput(const FrameOutput& output) {
    if (m_impl->output == output || output.box.width() < 2 || output.box.height() < 2) return false;
    // Images that stay on the card are scaled by it when they are shown: nothing has to be decoded again.
    if (m_impl->direct) { m_impl->output = output; return false; }
    m_impl->output = output;
    const auto size=frameSize();
    auto& pool=m_impl->spare;
    pool.erase(std::remove_if(pool.begin(),pool.end(),[size](const QImage& image) { return image.size()!=size; }),pool.end());
    return true;
}
bool ClipReader::scaledOnDevice() const { return m_impl->scaled; }
QSize ClipReader::frameSize() const {
    const QRect whole(QPoint(), m_impl->info.size); const auto region = m_impl->output.crop.isValid() ? m_impl->output.crop.intersected(whole) : whole;
    return m_impl->outputSize(region.isEmpty() ? whole.size() : region.size());
}
void ClipReader::readUntil(qint64 endMs, const std::atomic_bool& stop, bool videoOnly, qint64 videoEndMs, qint64 presentMs) {
    auto& reader = *m_impl; reader.presentMs = presentMs; reader.presentMoves = !videoOnly && presentMs >= 0; reader.presentSince = std::chrono::steady_clock::now();
    if (!videoOnly) reader.previewStart=-1;
    // Container packet order is not necessarily timestamp order. In particular,
    // GSR MP4 files may deliver video a second ahead of the other tracks.
    // Wait for each decoded stream and defer ahead-of-time packets, so neither
    // audio gets replaced by silence nor the current video frame gets evicted.
    const Decoder* videoDecoder = reader.info.videoStream >= 0 ? reader.decoders[size_t(reader.info.videoStream)].get() : nullptr;
    const auto needs = [endMs, videoEndMs, videoDecoder](const Decoder& decoder) {
        const qint64 end = videoEndMs >= 0 && &decoder == videoDecoder ? std::min(endMs, videoEndMs) : endMs;
        return !decoder.flushed && decoder.decodedMs < std::min(end, decoder.endMs);
    };
    try {
        for (int budget = 0; budget < 16384 && !stop; ++budget) {
            bool missing = false;
            for (size_t index = 0; index < reader.decoders.size(); ++index) {
                auto& decoder = reader.decoders[index]; if (!decoder || !decoder->enabled || (videoOnly && int(index) != reader.info.videoStream)) continue;
                while (!stop && needs(*decoder) && !decoder->pending.empty()) {
                    auto* packet = decoder->pending.front(); decoder->pending.pop_front(); reader.pendingBytes -= packet->size;
                    const int sent = avcodec_send_packet(decoder->context, packet); av_packet_free(&packet); check(sent, "Paquet différé"); reader.receive(int(index));
                }
                if (reader.eof && needs(*decoder) && decoder->pending.empty() && !decoder->flushed) {
                    check(avcodec_send_packet(decoder->context, nullptr), "Fin de lecture"); reader.receive(int(index)); decoder->flushed = true;
                }
                missing |= needs(*decoder);
            }
            if (!missing || reader.eof || stop) break;
            const int result = av_read_frame(reader.file, reader.packet);
            // Interrupted, by the flag of this reading or by one raised since: nothing is wrong with the
            // clip. The file forgets the interruption, and the next reading starts again from here.
            if (result == AVERROR_EXIT) { reader.clearInterruption(); return; }
            if (result == AVERROR_EOF) {
                reader.eof = true;
                continue;
            }
            check(result, "Lecture du clip");
            const int index = reader.packet->stream_index;
            if (reader.packet->dts != AV_NOPTS_VALUE) reader.readMs = std::max(reader.readMs, av_rescale_q(reader.packet->dts, reader.file->streams[index]->time_base, {1, 1000}) - reader.originUs / 1000);
            if (reader.decoders[size_t(index)] && reader.decoders[size_t(index)]->enabled) {
                auto& decoder = *reader.decoders[size_t(index)];
                if (needs(decoder) && (!videoOnly || index == reader.info.videoStream)) { check(avcodec_send_packet(decoder.context, reader.packet), "Paquet de lecture"); reader.receive(index); }
                else {
                    auto* copy = av_packet_clone(reader.packet); if (!copy) throw std::bad_alloc();
                    decoder.pending.push_back(copy); reader.pendingBytes += copy->size;
                    if (reader.pendingBytes > 64 * 1024 * 1024) throw std::runtime_error(trText("Les pistes de ce fichier sont trop décalées pour l'aperçu en mémoire.").toStdString());
                }
            }
            av_packet_unref(reader.packet);
        }
    } catch (const ReadInterrupted&) { reader.clearInterruption(); }
}
qint64 ClipReader::frameTime() const { return m_impl->lastImageMs; }
QImage ClipReader::frameAt(qint64 positionMs) {
    auto& reader = *m_impl;
    while (!reader.video.empty() && (reader.video.front().ms <= positionMs || reader.lastImage.isNull())) {
        reader.recycle(std::move(reader.lastImage)); reader.lastImageMs = reader.video.front().ms; reader.lastImage = std::move(reader.video.front().image); reader.video.pop_front();
    }
    return reader.lastImage;
}
void ClipReader::mix(qint64 first, int count, const QList<TrackEdit>& tracks, float* output) {
    std::fill_n(output, size_t(count) * 2, 0.0f);
    for (const auto& track : tracks) {
        if (track.stream < 0 || size_t(track.stream) >= m_impl->audio.size()) continue;
        auto& queue = m_impl->audio[size_t(track.stream)];
        const DenoisedSound* cleaned = track.denoise == TrackDenoise::None ? nullptr : m_impl->cleanedSound(track);
        if (cleaned && !track.muted) cleaned->addTo(first, count, track.volume, output);
        for (auto it = queue.begin(); it != queue.end();) {
            const qint64 end = it->start + qint64(it->data.size() / 2);
            if (!track.muted && !cleaned) for (qint64 sample = std::max(first, it->start); sample < std::min(first + count, end); ++sample) {
                const size_t input = size_t(sample - it->start) * 2, destination = size_t(sample - first) * 2;
                output[destination] += float(it->data[input] * track.volume); output[destination + 1] += float(it->data[input + 1] * track.volume);
            }
            if (end <= first + count) it = queue.erase(it); else ++it;
        }
    }
    for (int i = 0; i < count * 2; ++i) output[i] = std::isfinite(output[i]) ? std::clamp(output[i], -1.0f, 1.0f) : 0;
}
ClipInfo readContainerHeader(const QString& path) {
    ClipInfo info;
    AVFormatContext* file=nullptr;
    AVDictionary* options=nullptr;
    av_dict_set(&options,"protocol_whitelist","file",0);
    const int opened=avformat_open_input(&file,path.toUtf8().constData(),nullptr,&options);
    av_dict_free(&options);
    if (opened<0) return info;
    info.path=path;
    if (const auto* tag=av_dict_get(file->metadata,"comment",nullptr,0)) info.compressed=std::strstr(tag->value,compressedMark)!=nullptr;
    if (file->duration!=AV_NOPTS_VALUE && file->duration>0) info.durationMs=file->duration/1000;
    for (unsigned i=0;i<file->nb_streams && i<128;++i) {
        const auto* stream=file->streams[i];
        const auto* codec=stream->codecpar;
        if (codec->codec_type==AVMEDIA_TYPE_AUDIO && info.audio.size()<16) {
            info.audio.append(ClipAudioInfo{int(i),{},{}});
        } else if (info.videoStream<0 && codec->codec_type==AVMEDIA_TYPE_VIDEO && !(stream->disposition&AV_DISPOSITION_ATTACHED_PIC)) {
            info.videoStream=int(i);
            info.size={codec->width,codec->height};
            const auto rate=stream->avg_frame_rate;
            info.fps=rate.den && rate.num ? av_q2d(rate) : 0.;
            if (info.durationMs<=0 && stream->duration>0 && stream->time_base.den>0)
                info.durationMs=av_rescale_q(stream->duration,stream->time_base,{1,1000});
        }
    }
    avformat_close_input(&file);
    return info;
}
bool compressedByClipsapp(const QString& path) { return readContainerHeader(path).compressed; }
bool copyStartsCleanly(const QString& path, qint64 startUs) {
    AVFormatContext* file = nullptr; AVDictionary* options = nullptr; av_dict_set(&options, "protocol_whitelist", "file", 0);
    const int opened = avformat_open_input(&file, path.toUtf8().constData(), nullptr, &options); av_dict_free(&options); if (opened < 0) return false;
    AVPacket* packet = av_packet_alloc(); bool clean = false;
    const int video = packet && avformat_find_stream_info(file, nullptr) >= 0 ? av_find_best_stream(file, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0) : -1;
    if (video >= 0) {
        // Sought the way the export seeks it, from the start of the file.
        const qint64 origin = file->start_time == AV_NOPTS_VALUE ? 0 : file->start_time;
        if (avformat_seek_file(file, -1, INT64_MIN, startUs + origin, startUs + origin, 0) >= 0) {
            qint64 key = AV_NOPTS_VALUE; int after = 0; bool leading = false;
            while (after < 32 && !leading && av_read_frame(file, packet) >= 0) {
                if (packet->stream_index == video && packet->pts != AV_NOPTS_VALUE) {
                    if (key == AV_NOPTS_VALUE) { key = packet->pts; if (!(packet->flags & AV_PKT_FLAG_KEY)) leading = true; }
                    else { leading = packet->pts < key; ++after; }
                }
                av_packet_unref(packet);
            }
            clean = key != AV_NOPTS_VALUE && !leading && std::abs(av_rescale_q(key, file->streams[video]->time_base, {1, 1000000}) - origin - startUs) <= 500;
        }
    }
    av_packet_free(&packet); avformat_close_input(&file); return clean;
}
QString videoCodecOf(const QString& path) {
    AVFormatContext* file = nullptr; if (avformat_open_input(&file, path.toUtf8().constData(), nullptr, nullptr) < 0) return {};
    QString codec; for (unsigned index = 0; index < file->nb_streams; ++index) if (const auto* parameters = file->streams[index]->codecpar; parameters->codec_type == AVMEDIA_TYPE_VIDEO && !(file->streams[index]->disposition & AV_DISPOSITION_ATTACHED_PIC)) { codec = QString::fromUtf8(avcodec_get_name(parameters->codec_id)); break; }
    avformat_close_input(&file); return codec;
}
}
