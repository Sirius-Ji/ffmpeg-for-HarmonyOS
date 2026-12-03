#include "capability_report.h"

#include <sstream>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/pixfmt.h>
}

std::string VideoCapabilityReportJson() {
    std::ostringstream os;
    os << "{\"encoders\":[";
    bool first = true;
    const char *names[] = {"h264_ohcodec", "hevc_ohcodec"};
    for (const char *name : names) {
        const AVCodec *c = avcodec_find_encoder_by_name(name);
        if (!c) continue;
        AVCodecContext *ctx = avcodec_alloc_context3(c);
        if (!ctx) continue;
        ctx->width = 1280;
        ctx->height = 720;
        ctx->pix_fmt = AV_PIX_FMT_NV12;
        ctx->time_base = AVRational{1, 30};
        ctx->framerate = AVRational{30, 1};
        ctx->bit_rate = 4000000;
        ctx->gop_size = 30;
        ctx->max_b_frames = 0;
        AVDictionary *opts = nullptr;
        av_dict_set(&opts, "allow_sw", "1", 0);
        int er = avcodec_open2(ctx, c, &opts);
        av_dict_free(&opts);
        avcodec_free_context(&ctx);
        if (er >= 0) {
            if (!first) os << ",";
            first = false;
            os << "{\"name\":\"" << name << "\",\"hardware\":false}";
        }
    }
    os << "]}";
    return os.str();
}
