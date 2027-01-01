#include "audio_tempo.h"
#include "core/i18n.h"
#include <algorithm>
#include <stdexcept>
#include <QByteArray>
extern "C" {
#include <libavfilter/avfilter.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>
#include <libavutil/opt.h>
}

namespace clipsapp {
struct AudioTempo::State {
    AVFilterGraph* graph=avfilter_graph_alloc();
    AVFrame* pcm=av_frame_alloc();
    AVFilterContext *source=nullptr, *tempo=nullptr, *sink=nullptr;
    int64_t cursor=0;
    bool closed=false;
    ~State() { av_frame_free(&pcm); avfilter_graph_free(&graph); }
};
namespace {
void requireAudio(int result) {
    if (result<0) throw std::runtime_error(trText("Impossible d’adapter la vitesse du son.").toStdString());
}
}
AudioTempo::AudioTempo(double speed) : m(std::make_unique<State>()) {
    if (!m->graph || !m->pcm) throw std::bad_alloc();
    av_opt_set_int(m->graph,"threads",1,0);
    const auto add=[this](AVFilterContext** context,const char* name,const char* options) {
        const auto* filter=avfilter_get_by_name(name);
        if (!filter) throw std::runtime_error(trText("Filtre audio indisponible.").toStdString());
        requireAudio(avfilter_graph_create_filter(context,filter,name,options,nullptr,m->graph));
    };
    add(&m->source,"abuffer","sample_rate=48000:time_base=1/48000:channel_layout=stereo:sample_fmt=flt");
    add(&m->tempo,"atempo",QByteArray::number(speed).constData());
    add(&m->sink,"abuffersink",nullptr);
    requireAudio(avfilter_link(m->source,0,m->tempo,0));
    requireAudio(avfilter_link(m->tempo,0,m->sink,0));
    requireAudio(avfilter_graph_config(m->graph,nullptr));
}
AudioTempo::~AudioTempo()=default;
void AudioTempo::push(const float* stereo,int frames) {
    if (m->closed) return;
    if (frames<=0) {
        requireAudio(av_buffersrc_add_frame_flags(m->source,nullptr,0));
        m->closed=true;
        return;
    }
    auto* f=m->pcm;
    av_frame_unref(f);
    f->format=AV_SAMPLE_FMT_FLT;
    f->sample_rate=48000;
    av_channel_layout_default(&f->ch_layout,2);
    f->nb_samples=frames; f->pts=m->cursor;
    requireAudio(av_frame_get_buffer(f,0));
    std::copy_n(stereo,2*frames,reinterpret_cast<float*>(f->data[0]));
    m->cursor+=frames;
    requireAudio(av_buffersrc_add_frame_flags(m->source,f,0));
}
int AudioTempo::read(float* stereo,int frames) {
    auto* f=m->pcm;
    av_frame_unref(f);
    const int result=av_buffersink_get_samples(m->sink,f,frames);
    if (result==AVERROR(EAGAIN)) return 0;
    if (result==AVERROR_EOF) return -1;
    requireAudio(result);
    if (f->format!=AV_SAMPLE_FMT_FLT || f->ch_layout.nb_channels!=2 || f->nb_samples>frames)
        throw std::runtime_error(trText("Format de sortie inattendu.").toStdString());
    std::copy_n(reinterpret_cast<const float*>(f->data[0]),2*f->nb_samples,stereo);
    return f->nb_samples;
}
}
