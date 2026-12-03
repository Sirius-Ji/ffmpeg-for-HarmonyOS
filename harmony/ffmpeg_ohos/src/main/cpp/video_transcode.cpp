#include "video_transcode.h"
#include "input_policy.h"

#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <dirent.h>
#include <fcntl.h>
#include <mutex>
#include <thread>
#include <chrono>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include <hilog/log.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <multimedia/player_framework/native_avcapability.h>
#include <multimedia/player_framework/native_avcodec_base.h>
#include <libavcodec/bsf.h>
#include <libavutil/opt.h>
#include <libavutil/channel_layout.h>
#include <libavfilter/avfilter.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#undef LOG_DOMAIN
#undef LOG_TAG
#define LOG_DOMAIN 0xFF01
#define LOG_TAG "FFM1"

namespace {
static std::string EscapeText(const std::string &in) {
    std::string out;
    for (char c : in) {
        if (c == '\\' || c == '\'' || c == ':') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}
static AVFrame *RotateLogo(AVFrame *src, int degrees) {
    if (!src || src->format != AV_PIX_FMT_RGBA) return nullptr;
    const double rad = degrees * 3.141592653589793 / 180.0;
    const double c = std::cos(rad), s = std::sin(rad);
    const int w = src->width, h = src->height;
    const int ow = (int)std::ceil(std::fabs(w * c) + std::fabs(h * s));
    const int oh = (int)std::ceil(std::fabs(w * s) + std::fabs(h * c));
    AVFrame *out = av_frame_alloc();
    out->format = AV_PIX_FMT_RGBA;
    out->width = ow;
    out->height = oh;
    if (av_frame_get_buffer(out, 32) < 0) { av_frame_free(&out); return nullptr; }
    const float cx = (w - 1) * 0.5f, cy = (h - 1) * 0.5f;
    const float ncx = (ow - 1) * 0.5f, ncy = (oh - 1) * 0.5f;
    const uint8_t *sp = src->data[0];
    uint8_t *dp = out->data[0];
    const int sl = src->linesize[0], dl = out->linesize[0];
    memset(dp, 0, (size_t)dl * oh);
    for (int y = 0; y < oh; ++y) {
        for (int x = 0; x < ow; ++x) {
            const float dx = x - ncx, dy = y - ncy;
            const float sx = c * dx + s * dy + cx;
            const float sy = -s * dx + c * dy + cy;
            if (sx < 0 || sy < 0 || sx >= w || sy >= h) continue;
            const int ix = (int)(sx + 0.5f), iy = (int)(sy + 0.5f);
            memcpy(dp + y * dl + x * 4, sp + iy * sl + ix * 4, 4);
        }
    }
    OH_LOG_INFO(LOG_APP, "[overlay] rotated logo %dx%d -> %dx%d angle=%{public}d", w, h, ow, oh, degrees);
    return out;
}

static AVFrame *LoadImageToFrame(const std::string &path, std::string *err) {
    AVFormatContext *fmt = nullptr;
    if (avformat_open_input(&fmt, path.c_str(), nullptr, nullptr) < 0) {
        *err = "open failed"; return nullptr;
    }
    avformat_find_stream_info(fmt, nullptr);
    int idx = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (idx < 0) { avformat_close_input(&fmt); *err = "no video stream"; return nullptr; }
    AVCodecParameters *par = fmt->streams[idx]->codecpar;
    const AVCodec *dec = avcodec_find_decoder(par->codec_id);
    AVCodecContext *ctx = dec ? avcodec_alloc_context3(dec) : nullptr;
    int pr = ctx ? avcodec_parameters_to_context(ctx, par) : -1;
    int cr = (ctx && pr >= 0) ? avcodec_open2(ctx, dec, nullptr) : -1;
    if (!ctx || pr < 0 || cr < 0) {
        char eb[128] = {0}; av_strerror(cr, eb, sizeof(eb));
        OH_LOG_ERROR(LOG_APP, "[overlay] codec=%{public}d dec=%{public}p pr=%{public}d cr=%{public}d err=%{public}s",
                     par->codec_id, dec, pr, cr, eb);
        avcodec_free_context(&ctx); avformat_close_input(&fmt); *err = "decoder open failed"; return nullptr;
    }
    AVPacket *pkt = av_packet_alloc();
    AVFrame *pic = av_frame_alloc();
    AVFrame *rgba = nullptr;
    while (av_read_frame(fmt, pkt) >= 0) {
        if (pkt->stream_index == idx && avcodec_send_packet(ctx, pkt) == 0 &&
            avcodec_receive_frame(ctx, pic) == 0) {
            rgba = av_frame_alloc();
            rgba->format = AV_PIX_FMT_RGBA; rgba->width = pic->width; rgba->height = pic->height;
            if (av_frame_get_buffer(rgba, 32) < 0) { av_frame_free(&rgba); }
            else {
                SwsContext *sws = sws_getContext(pic->width, pic->height, (AVPixelFormat)pic->format,
                                                 pic->width, pic->height, AV_PIX_FMT_RGBA,
                                                 SWS_BILINEAR, nullptr, nullptr, nullptr);
                if (sws) { sws_scale(sws, pic->data, pic->linesize, 0, pic->height, rgba->data, rgba->linesize); sws_freeContext(sws); }
                else { av_frame_free(&rgba); }
            }
            av_packet_unref(pkt); break;
        }
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt); av_frame_free(&pic); avcodec_free_context(&ctx); avformat_close_input(&fmt);
    if (rgba) OH_LOG_INFO(LOG_APP, "[overlay] logo loaded w=%{public}d h=%{public}d fmt=%{public}d",
                          rgba->width, rgba->height, rgba->format);
    else *err = "decode failed";
    return rgba;
}
enum class SubtitleTimebase { Source, Output };

struct VideoPlan {
    bool trim = false;
    double trimStart = 0.0;
    double trimEnd = -1.0;
    bool crop = false;
    int cropW = 0;
    int cropH = 0;
    int cropX = INT_MIN;
    int cropY = INT_MIN;
    bool color = false;
    double brightness = 0.0;
    double contrast = 1.0;
    double saturation = 1.0;
    int temperature = 0;
    std::string textX = "20";
    std::string textY = "20";
    std::string imageX = "W-w-20";
    std::string imageY = "H-h-20";
    int rotate = 0;
    double speed = 1.0;
    double audioTempo = 1.0;
    int freqShift = 0;
    bool echo = false;
    std::string pipPath;
    double pipEnableStart = 2.0;
    double pipEnableEnd = 6.0;
    std::string pipX = "W-w-24";
    std::string pipY = "H-h-24";
    double mainVol = 1.0;
    double pipVol = 1.0;
    std::string subtitlePath;
    std::string fontsDir;
    std::string subtitleStyle;
    SubtitleTimebase subtitleTimebase = SubtitleTimebase::Source;
    std::string subtitleTempDir;
};

static bool HasJsonKey(const std::string &j, const char *key) {
    return j.find(std::string("\"") + key + "\"") != std::string::npos;
}
static double JsonNum(const std::string &j, const char *key, double def) {
    size_t p = j.find(std::string("\"") + key + "\"");
    if (p == std::string::npos) return def;
    p = j.find(':', p);
    if (p == std::string::npos) return def;
    return strtod(j.c_str() + p + 1, nullptr);
}
static std::string JsonStr(const std::string &j, const char *key, const std::string &def) {
    size_t p = j.find(std::string("\"") + key + "\"");
    if (p == std::string::npos) return def;
    p = j.find(':', p);
    if (p == std::string::npos) return def;
    p = j.find('"', p);
    if (p == std::string::npos) return def;
    size_t e = j.find('"', p + 1);
    if (e == std::string::npos) return def;
    return j.substr(p + 1, e - p - 1);
}
static VideoPlan ParseVideoPlan(const std::string &j) {
    VideoPlan p;
    if (j.empty()) return p;
    p.trim = HasJsonKey(j, "trimStart") || HasJsonKey(j, "trimEnd");
    p.trimStart = JsonNum(j, "trimStart", 0.0);
    p.trimEnd = JsonNum(j, "trimEnd", -1.0);
    p.crop = JsonNum(j, "cropW", 0) > 0 && JsonNum(j, "cropH", 0) > 0;
    p.cropW = (int)JsonNum(j, "cropW", 0);
    p.cropH = (int)JsonNum(j, "cropH", 0);
    p.cropX = HasJsonKey(j, "cropX") ? (int)JsonNum(j, "cropX", 0) : INT_MIN;
    p.cropY = HasJsonKey(j, "cropY") ? (int)JsonNum(j, "cropY", 0) : INT_MIN;
    p.color = HasJsonKey(j, "brightness") || HasJsonKey(j, "contrast") ||
              HasJsonKey(j, "saturation") || HasJsonKey(j, "temperature");
    p.brightness = JsonNum(j, "brightness", 0.0);
    p.contrast = JsonNum(j, "contrast", 1.0);
    p.saturation = JsonNum(j, "saturation", 1.0);
    p.temperature = (int)JsonNum(j, "temperature", 0);
    p.textX = JsonStr(j, "textX", JsonStr(j, "x", p.textX));
    p.textY = JsonStr(j, "textY", JsonStr(j, "y", p.textY));
    p.imageX = JsonStr(j, "imageX", JsonStr(j, "x", p.imageX));
    p.imageY = JsonStr(j, "imageY", JsonStr(j, "y", p.imageY));
    p.rotate = (int)JsonNum(j, "rotate", 0);
    if (p.rotate < 0) p.rotate = 0;
    if (p.rotate > 360) p.rotate = 360;
    p.speed = JsonNum(j, "speed", 1.0);
    if (p.speed < 0.25) p.speed = 0.25;
    if (p.speed > 4.0) p.speed = 4.0;
    p.audioTempo = JsonNum(j, "atempo", p.speed);
    if (p.audioTempo < 0.25) p.audioTempo = 0.25;
    if (p.audioTempo > 4.0) p.audioTempo = 4.0;
    p.freqShift = (int)JsonNum(j, "freqShift", 0);
    p.echo = HasJsonKey(j, "echo") && JsonNum(j, "echo", 0) != 0;
    p.pipPath = JsonStr(j, "pipPath", "");
    p.pipEnableStart = JsonNum(j, "pipEnableStart", 2.0);
    p.pipEnableEnd = JsonNum(j, "pipEnableEnd", 6.0);
    p.pipX = JsonStr(j, "pipX", p.pipX);
    p.pipY = JsonStr(j, "pipY", p.pipY);
    p.mainVol = JsonNum(j, "mainVol", 1.0);
    p.pipVol = JsonNum(j, "pipVol", 1.0);
    if (p.mainVol < 0.0) p.mainVol = 0.0;
    if (p.mainVol > 2.0) p.mainVol = 2.0;
    if (p.pipVol < 0.0) p.pipVol = 0.0;
    if (p.pipVol > 2.0) p.pipVol = 2.0;
    p.subtitlePath = JsonStr(j, "subtitlePath", "");
    p.fontsDir = JsonStr(j, "fontsDir", JsonStr(j, "fontsdir", ""));
    p.subtitleStyle = JsonStr(j, "subtitleStyle", "");
    p.subtitleTempDir = JsonStr(j, "subtitleTempDir", "");
    const std::string tb = JsonStr(j, "subtitleTimebase", "source");
    if (tb == "output") {
        p.subtitleTimebase = SubtitleTimebase::Output;
    } else if (tb == "source") {
        p.subtitleTimebase = SubtitleTimebase::Source;
    } else {
        p.subtitleTimebase = SubtitleTimebase::Source;
        OH_LOG_WARN(LOG_APP, "[subs] invalid subtitleTimebase=%{public}s; use source", tb.c_str());
    }
    return p;
}

static std::string TrimCopy(const std::string &s) {
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) b++;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) e--;
    return s.substr(b, e - b);
}

static bool ParseSrtMs(const std::string &s, int64_t *ms) {
    int h = 0, m = 0, sec = 0, millis = 0;
    char tail = 0;
    if (sscanf(s.c_str(), "%d:%d:%d,%d%c", &h, &m, &sec, &millis, &tail) < 4) return false;
    if (h < 0 || m < 0 || m > 59 || sec < 0 || sec > 59 || millis < 0 || millis > 999) return false;
    *ms = ((int64_t)h * 3600 + m * 60 + sec) * 1000 + millis;
    return true;
}

static bool ParseAssMs(const std::string &s, int64_t *ms) {
    int h = 0, m = 0, sec = 0, cs = 0;
    char tail = 0;
    if (sscanf(s.c_str(), "%d:%d:%d.%d%c", &h, &m, &sec, &cs, &tail) < 4) return false;
    if (h < 0 || m < 0 || m > 59 || sec < 0 || sec > 59 || cs < 0 || cs > 99) return false;
    *ms = ((int64_t)h * 3600 + m * 60 + sec) * 1000 + cs * 10;
    return true;
}

static std::string FormatSrtMs(int64_t ms) {
    if (ms < 0) ms = 0;
    int64_t h = ms / 3600000; ms %= 3600000;
    int64_t m = ms / 60000; ms %= 60000;
    int64_t s = ms / 1000; ms %= 1000;
    char b[48];
    snprintf(b, sizeof(b), "%02lld:%02lld:%02lld,%03lld",
             (long long)h, (long long)m, (long long)s, (long long)ms);
    return b;
}

static std::string FormatAssMs(int64_t ms) {
    if (ms < 0) ms = 0;
    int64_t h = ms / 3600000; ms %= 3600000;
    int64_t m = ms / 60000; ms %= 60000;
    int64_t s = ms / 1000; ms %= 1000;
    char b[48];
    snprintf(b, sizeof(b), "%lld:%02lld:%02lld.%02lld",
             (long long)h, (long long)m, (long long)s, (long long)(ms / 10));
    return b;
}

static bool MapSubtitleTime(int64_t srcStart, int64_t srcEnd, double trimStart,
                            double trimEnd, double speed, int64_t *outStart, int64_t *outEnd) {
    if (!std::isfinite(speed) || speed <= 0.0 || !std::isfinite(trimStart)) return false;
    int64_t trimStartMs = (int64_t)llround(trimStart * 1000.0);
    if (trimStartMs < 0) trimStartMs = 0;
    int64_t trimEndMs = trimEnd >= 0.0 ? (int64_t)llround(trimEnd * 1000.0) : INT64_MAX;
    if (trimEndMs != INT64_MAX && trimEndMs <= trimStartMs) return false;
    if (srcEnd <= trimStartMs) return false;
    if (srcStart < trimStartMs) srcStart = trimStartMs;
    if (trimEndMs != INT64_MAX) {
        if (srcStart >= trimEndMs) return false;
        if (srcEnd > trimEndMs) srcEnd = trimEndMs;
    }
    if (srcEnd <= srcStart) return false;
    int64_t os = (int64_t)llround((double)(srcStart - trimStartMs) / speed);
    int64_t oe = (int64_t)llround((double)(srcEnd - trimStartMs) / speed);
    if (os < 0) os = 0;
    if (oe <= os) return false;
    *outStart = os;
    *outEnd = oe;
    return true;
}

static bool ReadSubtitleLines(const std::string &path, std::vector<std::string> *out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out->push_back(line);
    }
    if (!out->empty() && out->front().size() >= 3 &&
        (unsigned char)out->front()[0] == 0xEF &&
        (unsigned char)out->front()[1] == 0xBB &&
        (unsigned char)out->front()[2] == 0xBF) {
        out->front().erase(0, 3);
    }
    return true;
}

class TempSubtitleFile {
public:
    ~TempSubtitleFile() {
        if (!path_.empty()) std::remove(path_.c_str());
    }
    bool Init(const std::string &source, const std::string &tempDir,
              const std::string &ext, std::string *error) {
        std::string dir = tempDir;
        if (dir.empty()) {
            size_t slash = source.find_last_of("/\\");
            dir = slash == std::string::npos ? "." : source.substr(0, slash);
        }
        static std::atomic<unsigned long> seq{0};
        char name[128];
        snprintf(name, sizeof(name), ".ffohos_sub_%ld_%lu.%s.tmp",
                 (long)getpid(), (unsigned long)seq.fetch_add(1), ext.c_str());
        path_ = dir + "/" + name;
        if (path_.size() > 900) {
            if (error) *error = "temporary subtitle path too long";
            path_.clear();
            return false;
        }
        int fd = open(path_.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (fd < 0) {
            if (error) *error = "create temp failed";
            path_.clear();
            return false;
        }
        close(fd);
        return true;
    }
    const std::string &Path() const { return path_; }
    void Clear() { path_.clear(); }
private:
    std::string path_;
};

static std::string ResolveSubtitleTempDir(const std::string &requested,
                                          const std::string &source) {
    auto writable = [](const std::string &d) {
        return !d.empty() && access(d.c_str(), W_OK) == 0;
    };
    if (writable(requested)) return requested;
    size_t slash = source.find_last_of("/\\");
    std::string parent = slash == std::string::npos ? "." : source.substr(0, slash);
    size_t files = parent.rfind("/files");
    if (files != std::string::npos) {
        std::string cache = parent.substr(0, files) + "/cache";
        if (writable(cache)) return cache;
    }
    if (writable(parent)) return parent;
    return requested;
}

static void CleanupTempSubtitles(const std::string &dir) {
    if (dir.empty()) return;
    DIR *d = opendir(dir.c_str());
    if (!d) return;
    struct dirent *ent = nullptr;
    while ((ent = readdir(d)) != nullptr) {
        std::string name = ent->d_name;
        if (name.rfind(".ffohos_sub_", 0) == 0 &&
            name.size() >= 4 && name.substr(name.size() - 4) == ".tmp") {
            std::string p = dir + "/" + name;
            if (unlink(p.c_str()) == 0) {
                OH_LOG_INFO(LOG_APP, "[subs] removed stale temp=%{public}s", p.c_str());
            }
        }
    }
    closedir(d);
}

static bool RewriteSrt(const std::string &path, const std::string &outPath,
                       double trimStart, double trimEnd, double speed,
                       int *dropped, std::string *error) {
    std::vector<std::string> lines;
    if (!ReadSubtitleLines(path, &lines)) { if (error) *error = "read failed"; return false; }
    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
    if (!out) { if (error) *error = "open temp failed"; return false; }
    size_t i = 0;
    bool first = true;
    while (i < lines.size()) {
        while (i < lines.size() && TrimCopy(lines[i]).empty()) i++;
        if (i >= lines.size()) break;
        std::vector<std::string> block;
        while (i < lines.size() && !TrimCopy(lines[i]).empty()) block.push_back(lines[i++]);
        if (block.size() < 2) { if (error) *error = "malformed cue"; return false; }
        size_t timing = block[0].find("-->") != std::string::npos ? 0 : 1;
        if (timing >= block.size()) { if (error) *error = "missing timing"; return false; }
        const std::string &tl = block[timing];
        size_t arrow = tl.find("-->");
        if (arrow == std::string::npos) { if (error) *error = "missing arrow"; return false; }
        std::string left = TrimCopy(tl.substr(0, arrow));
        std::string right = TrimCopy(tl.substr(arrow + 3));
        size_t sp = right.find_first_of(" \t");
        std::string endToken = sp == std::string::npos ? right : right.substr(0, sp);
        std::string suffix = sp == std::string::npos ? "" : right.substr(sp);
        int64_t ss = 0, se = 0, os = 0, oe = 0;
        if (!ParseSrtMs(left, &ss) || !ParseSrtMs(endToken, &se)) {
            if (error) *error = "bad timing";
            return false;
        }
        if (!MapSubtitleTime(ss, se, trimStart, trimEnd, speed, &os, &oe)) {
            (*dropped)++;
            continue;
        }
        if (!first) out << "\n";
        first = false;
        if (timing == 1) out << block[0] << "\n";
        out << FormatSrtMs(os) << " --> " << FormatSrtMs(oe) << suffix << "\n";
        for (size_t k = timing + 1; k < block.size(); ++k) out << block[k] << "\n";
    }
    return true;
}

static std::vector<std::string> SplitAssFields(const std::string &rest, size_t count) {
    std::vector<std::string> fields;
    size_t pos = 0;
    for (size_t i = 0; i + 1 < count; ++i) {
        size_t comma = rest.find(',', pos);
        if (comma == std::string::npos) return {};
        fields.push_back(rest.substr(pos, comma - pos));
        pos = comma + 1;
    }
    fields.push_back(rest.substr(pos));
    return fields;
}

static bool RewriteAss(const std::string &path, const std::string &outPath,
                       double trimStart, double trimEnd, double speed,
                       int *dropped, std::string *error) {
    std::vector<std::string> lines;
    if (!ReadSubtitleLines(path, &lines)) { if (error) *error = "read failed"; return false; }
    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
    if (!out) { if (error) *error = "open temp failed"; return false; }
    bool inEvents = false;
    bool sawEvents = false;
    int startIdx = -1, endIdx = -1;
    size_t fieldCount = 0;
    for (const std::string &line : lines) {
        std::string t = TrimCopy(line);
        if (t == "[Events]") { inEvents = true; sawEvents = true; out << line << "\n"; continue; }
        if (inEvents && t.size() > 1 && t.front() == '[') { inEvents = false; }
        if (inEvents && t.rfind("Format:", 0) == 0) {
            std::string rest = TrimCopy(t.substr(7));
            std::vector<std::string> f;
            size_t pos = 0;
            while (true) {
                size_t comma = rest.find(',', pos);
                if (comma == std::string::npos) { f.push_back(rest.substr(pos)); break; }
                f.push_back(rest.substr(pos, comma - pos));
                pos = comma + 1;
            }
            if (f.empty()) { if (error) *error = "bad Event Format"; return false; }
            fieldCount = f.size();
            startIdx = endIdx = -1;
            for (size_t k = 0; k < f.size(); ++k) {
                std::string n = TrimCopy(f[k]);
                if (n == "Start") startIdx = (int)k;
                if (n == "End") endIdx = (int)k;
            }
            if (startIdx < 0 || endIdx < 0) { if (error) *error = "Event Format missing Start/End"; return false; }
            out << line << "\n";
            continue;
        }
        if (inEvents && t.rfind("Dialogue:", 0) == 0) {
            if (startIdx < 0 || endIdx < 0 || fieldCount == 0) {
                if (error) *error = "Dialogue before Format";
                return false;
            }
            std::string rest = line.substr(line.find(':') + 1);
            if (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.erase(0, 1);
            std::vector<std::string> f = SplitAssFields(rest, fieldCount);
            if (f.size() != fieldCount) { if (error) *error = "bad Dialogue fields"; return false; }
            int64_t ss = 0, se = 0, os = 0, oe = 0;
            if (!ParseAssMs(TrimCopy(f[startIdx]), &ss) || !ParseAssMs(TrimCopy(f[endIdx]), &se)) {
                if (error) *error = "bad ASS timing";
                return false;
            }
            if (!MapSubtitleTime(ss, se, trimStart, trimEnd, speed, &os, &oe)) {
                (*dropped)++;
                continue;
            }
            f[startIdx] = FormatAssMs(os);
            f[endIdx] = FormatAssMs(oe);
            out << "Dialogue:";
            for (size_t k = 0; k < f.size(); ++k) out << (k ? "," : "") << f[k];
            out << "\n";
            continue;
        }
        out << line << "\n";
    }
    if (!sawEvents) { if (error) *error = "missing [Events]"; return false; }
    return true;
}

static bool RewriteSubtitleToOutputTime(const std::string &source,
                                        const std::string &tempDir,
                                        double trimStart, double trimEnd, double speed,
                                        TempSubtitleFile *temp, std::string *error,
                                        int *dropped, std::string *format) {
    std::string ext = source;
    size_t slash = ext.find_last_of("/\\");
    if (slash != std::string::npos) ext = ext.substr(slash + 1);
    size_t dot = ext.find_last_of('.');
    if (dot == std::string::npos) { if (error) *error = "missing subtitle extension"; return false; }
    std::string e = ext.substr(dot + 1);
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    if (e != "srt" && e != "ass") {
        if (error) *error = "source timebase supports SRT/ASS only";
        return false;
    }
    std::string resolvedDir = ResolveSubtitleTempDir(tempDir, source);
    CleanupTempSubtitles(resolvedDir);
    if (!temp->Init(source, resolvedDir, e, error)) return false;
    *format = e;
    *dropped = 0;
    bool ok = e == "srt"
        ? RewriteSrt(source, temp->Path(), trimStart, trimEnd, speed, dropped, error)
        : RewriteAss(source, temp->Path(), trimStart, trimEnd, speed, dropped, error);
    if (!ok) return false;
    if (chmod(temp->Path().c_str(), S_IRUSR | S_IWUSR) != 0) {
        if (error) *error = "chmod 0600 failed";
        return false;
    }
    return true;
}

static std::string JsonStringArray(const std::vector<std::string> &items) {
    std::string out = "[";
    for (size_t i = 0; i < items.size(); ++i) {
        if (i) out += ",";
        out += "\"";
        for (char c : items[i]) {
            if (c == '"' || c == '\\') out += '\\';
            out += c;
        }
        out += "\"";
    }
    return out + "]";
}

static std::string BuildWarningsJson(const std::string &optionsJson) {
    VideoPlan p = ParseVideoPlan(optionsJson);
    std::vector<std::string> warnings;
    if (p.subtitlePath.empty()) return "[]";
    std::string lower = p.subtitlePath;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return (char)std::tolower(c); });
    const bool vtt = lower.size() >= 4 && lower.substr(lower.size() - 4) == ".vtt";
    if (vtt && p.subtitleTimebase == SubtitleTimebase::Source) {
        warnings.push_back("WebVTT in source timebase is unsupported; subtitles skipped; use output");
    }
    if (access(p.subtitlePath.c_str(), R_OK) != 0) {
        warnings.push_back("subtitle file missing; subtitles skipped");
    }
    bool hasFont = false;
    if (!p.fontsDir.empty()) {
        DIR *d = opendir(p.fontsDir.c_str());
        if (d) {
            struct dirent *ent = nullptr;
            while ((ent = readdir(d)) != nullptr) {
                std::string n = ent->d_name;
                std::string nl = n;
                std::transform(nl.begin(), nl.end(), nl.begin(),
                               [](unsigned char c) { return (char)std::tolower(c); });
                if (nl.size() >= 4 &&
                    (nl.substr(nl.size() - 4) == ".ttf" || nl.substr(nl.size() - 4) == ".otf" ||
                     nl.substr(nl.size() - 4) == ".ttc")) {
                    hasFont = true;
                    break;
                }
            }
            closedir(d);
        }
    }
    if (!hasFont) warnings.push_back("font directory has no TTF/OTF/TTC; font fallback may occur");
    return JsonStringArray(warnings);
}

class AudioFilterGraph {
public:
    ~AudioFilterGraph() { if (graph_) avfilter_graph_free(&graph_); }
    bool Init(const VideoPlan &plan, float volume) {
        graph_ = avfilter_graph_alloc();
        if (!graph_) return false;
        if (avfilter_graph_create_filter(&src_, avfilter_get_by_name("abuffer"), "ain",
            "sample_rate=48000:sample_fmt=fltp:channel_layout=stereo:time_base=1/48000",
            nullptr, graph_) < 0) return false;
        AVFilterContext *prev = src_;
        auto add = [&](AVFilterContext **ctx, const char *name, const char *args) -> bool {
            if (avfilter_graph_create_filter(ctx, avfilter_get_by_name(name), name, args, nullptr, graph_) < 0) return false;
            if (avfilter_link(prev, 0, *ctx, 0) < 0) return false;
            prev = *ctx;
            return true;
        };
        if (plan.trim) {
            char a[96];
            if (plan.trimEnd >= 0.0)
                snprintf(a, sizeof(a), "start=%.3f:end=%.3f", plan.trimStart, plan.trimEnd);
            else
                snprintf(a, sizeof(a), "start=%.3f", plan.trimStart);
            if (!add(&trim_, "atrim", a)) return false;
            if (!add(&setpts_, "asetpts", "PTS-STARTPTS")) return false;
        }
        if (plan.audioTempo != 1.0) {
            char a[64];
            snprintf(a, sizeof(a), "tempo=%.5f", plan.audioTempo);
            if (!add(&tempo_, "atempo", a)) return false;
        }
        if (plan.freqShift != 0) {
            char a[64];
            snprintf(a, sizeof(a), "shift=%d:order=8:level=1", plan.freqShift);
            if (!add(&freq_, "afreqshift", a)) return false;
        }
        if (plan.echo) {
            if (!add(&echo_, "aecho", "0.8:0.9:40|60:0.4|0.3")) return false;
        }
        if (volume != 1.0f) {
            char a[32];
            snprintf(a, sizeof(a), "volume=%.3f", volume);
            if (!add(&vol_, "volume", a)) return false;
        }
        if (!add(&limit_, "alimiter", "limit=0.95")) return false;
        if (!add(&fmt_, "aformat", "sample_fmts=flt:sample_rates=48000:channel_layouts=stereo")) return false;
        if (avfilter_graph_create_filter(&sink_, avfilter_get_by_name("abuffersink"), "aout",
                                         nullptr, nullptr, graph_) < 0) return false;
        if (avfilter_link(prev, 0, sink_, 0) < 0) return false;
        if (avfilter_graph_config(graph_, nullptr) < 0) return false;
        ready_ = true;
        return true;
    }
    int Feed(const float *pcm, int frames, std::vector<float> *out) {
        if (!ready_) return -1;
        int off = 0;
        while (off < frames) {
            const int n = std::min(1024, frames - off);
            AVFrame *f = av_frame_alloc();
            f->format = AV_SAMPLE_FMT_FLTP;
            f->sample_rate = 48000;
            av_channel_layout_default(&f->ch_layout, 2);
            f->nb_samples = n;
            if (av_frame_get_buffer(f, 0) < 0) { av_frame_free(&f); return -1; }
            float *l = (float *)f->extended_data[0];
            float *r = (float *)f->extended_data[1];
            for (int i = 0; i < n; ++i) {
                l[i] = pcm[(size_t)(off + i) * 2];
                r[i] = pcm[(size_t)(off + i) * 2 + 1];
            }
            f->pts = off;
            int ret = av_buffersrc_add_frame_flags(src_, f, AV_BUFFERSRC_FLAG_KEEP_REF);
            av_frame_free(&f);
            if (ret < 0) return ret;
            Drain(out);
            off += n;
        }
        return 0;
    }
    int Flush(std::vector<float> *out) {
        if (!ready_) return -1;
        int ret = av_buffersrc_add_frame_flags(src_, nullptr, 0);
        if (ret < 0) return ret;
        return Drain(out, true);
    }
private:
    int Drain(std::vector<float> *out, bool eos = false) {
        for (;;) {
            AVFrame *f = av_frame_alloc();
            int r = av_buffersink_get_frame(sink_, f);
            if (r == AVERROR(EAGAIN)) { av_frame_free(&f); break; }
            if (r == AVERROR_EOF) { av_frame_free(&f); break; }
            if (r < 0) { av_frame_free(&f); return r; }
            const int n = f->nb_samples;
            if (f->format == AV_SAMPLE_FMT_FLT) {
                const float *p = (const float *)f->data[0];
                out->insert(out->end(), p, p + (size_t)n * 2);
            }
            av_frame_free(&f);
            if (eos) continue;
        }
        return 0;
    }
    AVFilterGraph *graph_ = nullptr;
    AVFilterContext *src_ = nullptr, *sink_ = nullptr, *trim_ = nullptr, *setpts_ = nullptr;
    AVFilterContext *tempo_ = nullptr, *freq_ = nullptr, *echo_ = nullptr, *vol_ = nullptr, *limit_ = nullptr, *fmt_ = nullptr;
    bool ready_ = false;
};

static bool DecodeAudioToFloat(const std::string &path, std::vector<float> *out) {
    AVFormatContext *fmt = nullptr;
    AVCodecContext *dec = nullptr;
    AVPacket *pkt = nullptr;
    AVFrame *frame = nullptr;
    SwrContext *swr = nullptr;
    bool ok = false;
    if (avformat_open_input(&fmt, path.c_str(), nullptr, nullptr) < 0) return false;
    if (avformat_find_stream_info(fmt, nullptr) < 0) return false;
    int idx = -1;
    for (unsigned i = 0; i < fmt->nb_streams; ++i) {
        if (fmt->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) { idx = (int)i; break; }
    }
    if (idx < 0) return false;
    {
        AVCodecParameters *par = fmt->streams[idx]->codecpar;
        const AVCodec *codec = avcodec_find_decoder(par->codec_id);
        if (!codec) return false;
        dec = avcodec_alloc_context3(codec);
        if (!dec || avcodec_parameters_to_context(dec, par) < 0 ||
            avcodec_open2(dec, codec, nullptr) < 0) return false;
        AVChannelLayout outLayout{};
        av_channel_layout_default(&outLayout, 2);
        if (swr_alloc_set_opts2(&swr, &outLayout, AV_SAMPLE_FMT_FLT, 48000,
                                &dec->ch_layout, dec->sample_fmt, dec->sample_rate,
                                0, nullptr) < 0 || swr_init(swr) < 0) {
            av_channel_layout_uninit(&outLayout);
            return false;
        }
        av_channel_layout_uninit(&outLayout);
        pkt = av_packet_alloc();
        frame = av_frame_alloc();
        if (!pkt || !frame) return false;
        while (av_read_frame(fmt, pkt) >= 0) {
            if (pkt->stream_index == idx && avcodec_send_packet(dec, pkt) == 0) {
                while (avcodec_receive_frame(dec, frame) == 0) {
                    const int maxOut = swr_get_out_samples(swr, frame->nb_samples);
                    if (maxOut <= 0) { av_frame_unref(frame); continue; }
                    const size_t base = out->size();
                    out->resize(base + (size_t)maxOut * 2);
                    uint8_t *dst[1] = {(uint8_t *)(out->data() + base)};
                    int got = swr_convert(swr, dst, maxOut,
                                          (const uint8_t **)frame->extended_data, frame->nb_samples);
                    if (got < 0) { av_frame_unref(frame); return false; }
                    out->resize(base + (size_t)got * 2);
                    av_frame_unref(frame);
                }
            }
            av_packet_unref(pkt);
        }
        avcodec_send_packet(dec, nullptr);
        while (avcodec_receive_frame(dec, frame) == 0) {
            const int maxOut = swr_get_out_samples(swr, frame->nb_samples);
            if (maxOut > 0) {
                const size_t base = out->size();
                out->resize(base + (size_t)maxOut * 2);
                uint8_t *dst[1] = {(uint8_t *)(out->data() + base)};
                int got = swr_convert(swr, dst, maxOut,
                                      (const uint8_t **)frame->extended_data, frame->nb_samples);
                if (got < 0) { av_frame_unref(frame); return false; }
                out->resize(base + (size_t)got * 2);
            }
            av_frame_unref(frame);
        }
        ok = true;
    }
done:
    if (frame) av_frame_free(&frame);
    if (pkt) av_packet_free(&pkt);
    if (swr) swr_free(&swr);
    if (dec) avcodec_free_context(&dec);
    if (fmt) avformat_close_input(&fmt);
    return ok && !out->empty();
}

class AudioMixGraph {
public:
    ~AudioMixGraph() { if (graph_) avfilter_graph_free(&graph_); }
    bool Init(float mainVol, float pipVol) {
        graph_ = avfilter_graph_alloc();
        if (!graph_) return false;
        const char *args = "sample_rate=48000:sample_fmt=fltp:channel_layout=stereo:time_base=1/48000";
        if (avfilter_graph_create_filter(&a_, avfilter_get_by_name("abuffer"), "amain", args, nullptr, graph_) < 0 ||
            avfilter_graph_create_filter(&b_, avfilter_get_by_name("abuffer"), "apip", args, nullptr, graph_) < 0) return false;
        if (avfilter_graph_create_filter(&va_, avfilter_get_by_name("volume"), "vmain", nullptr, nullptr, graph_) < 0 ||
            avfilter_graph_create_filter(&vb_, avfilter_get_by_name("volume"), "vpip", nullptr, nullptr, graph_) < 0) return false;
        char ma[32], mb[32];
        snprintf(ma, sizeof(ma), "volume=%.3f", mainVol);
        snprintf(mb, sizeof(mb), "volume=%.3f", pipVol);
        av_opt_set(va_, "volume", ma + 7, 0);
        av_opt_set(vb_, "volume", mb + 7, 0);
        if (avfilter_graph_create_filter(&fa_, avfilter_get_by_name("aformat"), "fmain",
                                         "sample_fmts=fltp:sample_rates=48000:channel_layouts=stereo", nullptr, graph_) < 0 ||
            avfilter_graph_create_filter(&fb_, avfilter_get_by_name("aformat"), "fpip",
                                         "sample_fmts=fltp:sample_rates=48000:channel_layouts=stereo", nullptr, graph_) < 0 ||
            avfilter_graph_create_filter(&mix_, avfilter_get_by_name("amix"), "mix",
                                         "inputs=2:duration=first:dropout_transition=2", nullptr, graph_) < 0 ||
            avfilter_graph_create_filter(&lim_, avfilter_get_by_name("alimiter"), "lim",
                                         "limit=0.95", nullptr, graph_) < 0 ||
            avfilter_graph_create_filter(&fmt_, avfilter_get_by_name("aformat"), "aoutfmt",
                                         "sample_fmts=flt:sample_rates=48000:channel_layouts=stereo", nullptr, graph_) < 0 ||
            avfilter_graph_create_filter(&sink_, avfilter_get_by_name("abuffersink"), "aout", nullptr, nullptr, graph_) < 0) return false;
        if (avfilter_link(a_, 0, va_, 0) < 0 || avfilter_link(va_, 0, fa_, 0) < 0 ||
            avfilter_link(fa_, 0, mix_, 0) < 0 || avfilter_link(b_, 0, vb_, 0) < 0 ||
            avfilter_link(vb_, 0, fb_, 0) < 0 || avfilter_link(fb_, 0, mix_, 1) < 0 ||
            avfilter_link(mix_, 0, lim_, 0) < 0 || avfilter_link(lim_, 0, fmt_, 0) < 0 ||
            avfilter_link(fmt_, 0, sink_, 0) < 0 ||
            avfilter_graph_config(graph_, nullptr) < 0) return false;
        ready_ = true;
        return true;
    }
    bool Process(const std::vector<float> &main, const std::vector<float> &pip, std::vector<float> *out) {
        if (!ready_) return false;
        const int n = (int)(main.size() / 2);
        if (n <= 0) return false;
        int off = 0;
        while (off < n) {
            const int chunk = std::min(1024, n - off);
            if (!feed(a_, main, off, chunk) || !feed(b_, pip, off, chunk)) return false;
            if (!Drain(out)) return false;
            off += chunk;
        }
        av_buffersrc_add_frame_flags(a_, nullptr, 0);
        av_buffersrc_add_frame_flags(b_, nullptr, 0);
        return Drain(out);
    }
private:
    bool feed(AVFilterContext *src, const std::vector<float> &pcm, int off, int n) {
        AVFrame *f = av_frame_alloc();
        if (!f) return false;
        f->format = AV_SAMPLE_FMT_FLTP;
        f->sample_rate = 48000;
        av_channel_layout_default(&f->ch_layout, 2);
        f->nb_samples = n;
        if (av_frame_get_buffer(f, 0) < 0) { av_frame_free(&f); return false; }
        float *l = (float *)f->extended_data[0];
        float *r = (float *)f->extended_data[1];
        for (int i = 0; i < n; ++i) {
            const size_t k = (size_t)(off + i) * 2;
            float a = k < pcm.size() ? pcm[k] : 0.0f;
            float b = k + 1 < pcm.size() ? pcm[k + 1] : 0.0f;
            l[i] = a; r[i] = b;
        }
        f->pts = off;
        int ret = av_buffersrc_add_frame_flags(src, f, AV_BUFFERSRC_FLAG_KEEP_REF);
        av_frame_free(&f);
        return ret >= 0;
    }
    bool Drain(std::vector<float> *out) {
        AVFrame *f = av_frame_alloc();
        if (!f) return false;
        for (;;) {
            int r = av_buffersink_get_frame(sink_, f);
            if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) { av_frame_free(&f); return true; }
            if (r < 0) { av_frame_free(&f); return false; }
            if (f->format == AV_SAMPLE_FMT_FLT) {
                const float *p = (const float *)f->data[0];
                out->insert(out->end(), p, p + (size_t)f->nb_samples * 2);
            } else if (f->format == AV_SAMPLE_FMT_FLTP) {
                const float *l = (const float *)f->extended_data[0];
                const float *r = (const float *)f->extended_data[1];
                for (int i = 0; i < f->nb_samples; ++i) { out->push_back(l[i]); out->push_back(r[i]); }
            }
            av_frame_unref(f);
        }
    }
    AVFilterGraph *graph_ = nullptr;
    AVFilterContext *a_ = nullptr, *b_ = nullptr, *va_ = nullptr, *vb_ = nullptr;
    AVFilterContext *fa_ = nullptr, *fb_ = nullptr, *mix_ = nullptr, *lim_ = nullptr;
    AVFilterContext *fmt_ = nullptr, *sink_ = nullptr;
    bool ready_ = false;
};

class PipVideo {
public:
    ~PipVideo() {
        if (pkt) av_packet_free(&pkt);
        if (rgba) av_frame_free(&rgba);
        if (frame) av_frame_free(&frame);
        if (sws) sws_freeContext(sws);
        if (dec) avcodec_free_context(&dec);
        if (fmt) avformat_close_input(&fmt);
    }
    bool Open(const std::string &path) {
        if (avformat_open_input(&fmt, path.c_str(), nullptr, nullptr) != 0) return false;
        if (avformat_find_stream_info(fmt, nullptr) < 0) return false;
        vidx = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (vidx < 0) return false;
        const AVCodec *c = avcodec_find_decoder(fmt->streams[vidx]->codecpar->codec_id);
        if (!c) return false;
        dec = avcodec_alloc_context3(c);
        if (!dec || avcodec_parameters_to_context(dec, fmt->streams[vidx]->codecpar) < 0 ||
            avcodec_open2(dec, c, nullptr) < 0) return false;
        pipW = dec->width;
        pipH = dec->height;
        frame = av_frame_alloc();
        rgba = av_frame_alloc();
        pkt = av_packet_alloc();
        return frame && rgba && pkt;
    }
    int Next(AVFrame **out) {
        while (!eof) {
            int rr = av_read_frame(fmt, pkt);
            if (rr < 0) { eof = true; break; }
            if (pkt->stream_index != vidx) { av_packet_unref(pkt); continue; }
            int sr = avcodec_send_packet(dec, pkt);
            av_packet_unref(pkt);
            if (sr < 0 && sr != AVERROR(EAGAIN)) continue;
            while (avcodec_receive_frame(dec, frame) == 0) {
                if (!rgba->data[0]) {
                    rgba->format = AV_PIX_FMT_RGBA;
                    rgba->width = frame->width;
                    rgba->height = frame->height;
                    if (av_frame_get_buffer(rgba, 32) < 0) return -1;
                    sws = sws_getContext(frame->width, frame->height, (AVPixelFormat)frame->format,
                                         frame->width, frame->height, AV_PIX_FMT_RGBA,
                                         SWS_BILINEAR, nullptr, nullptr, nullptr);
                    if (!sws) return -1;
                }
                sws_scale(sws, frame->data, frame->linesize, 0, frame->height,
                          rgba->data, rgba->linesize);
                rgba->pts = frame->pts;
                *out = rgba;
                return 1;
            }
        }
        if (eof && !flushed) {
            flushed = true;
            avcodec_send_packet(dec, nullptr);
            if (avcodec_receive_frame(dec, frame) == 0) {
                if (!rgba->data[0]) return 0;
                sws_scale(sws, frame->data, frame->linesize, 0, frame->height,
                          rgba->data, rgba->linesize);
                rgba->pts = frame->pts;
                *out = rgba;
                return 1;
            }
        }
        return 0;
    }
    int Width() const { return pipW; }
    int Height() const { return pipH; }
private:
    int pipW = 0, pipH = 0;
    AVFormatContext *fmt = nullptr;
    AVCodecContext *dec = nullptr;
    SwsContext *sws = nullptr;
    AVFrame *frame = nullptr, *rgba = nullptr;
    AVPacket *pkt = nullptr;
    int vidx = -1;
    bool eof = false, flushed = false;
};

class ImageOverlayFilter {
public:
    ~ImageOverlayFilter() {
        if (logoFrame_) av_frame_free(&logoFrame_);
        if (graph_) avfilter_graph_free(&graph_);
    }
    bool Init(int inW, int inH, int outW, int outH, int logoW, int logoH,
              const std::string &fontPath, const std::string &text, AVRational tb,
              const VideoPlan &plan) {
        graph_ = avfilter_graph_alloc();
        if (!graph_) return false;
        char mainArgs[192], logoArgs[192];
        snprintf(mainArgs, sizeof(mainArgs), "video_size=%dx%d:pix_fmt=nv12:time_base=%d/%d:pixel_aspect=1/1", inW, inH, tb.num, tb.den);
        snprintf(logoArgs, sizeof(logoArgs), "video_size=%dx%d:pix_fmt=rgba:time_base=%d/%d:pixel_aspect=1/1", logoW, logoH, tb.num, tb.den);
            const bool hasLogo = logoW > 0 && logoH > 0;
        OH_LOG_INFO(LOG_APP, "[plan] init in=%{public}dx%{public}d out=%{public}dx%{public}d logo=%{public}d trim=%{public}d crop=%{public}d color=%{public}d rotate=%{public}d speed=%.3f textX=%{public}s textY=%{public}s",
                    inW, inH, outW, outH, hasLogo ? 1 : 0, plan.trim ? 1 : 0,
                    plan.crop ? 1 : 0, plan.color ? 1 : 0, plan.rotate, plan.speed,
                    plan.textX.c_str(), plan.textY.c_str());
        OH_LOG_INFO(LOG_APP, "[plan] graph=main(buffer tb=%{public}d/%{public}d) -> C++trim(no setpts) -> crop/scale/color -> overlay -> subtitles -> drawtext -> format; speed compressed only at mux",
                    tb.num, tb.den);
        if (avfilter_graph_create_filter(&main_, avfilter_get_by_name("buffer"), "main", mainArgs, nullptr, graph_) < 0) {
            OH_LOG_ERROR(LOG_APP, "[plan] create main buffer failed");
            return false;
        }
        if (hasLogo) {
            snprintf(logoArgs, sizeof(logoArgs), "video_size=%dx%d:pix_fmt=rgba:time_base=%d/%d:pixel_aspect=1/1", logoW, logoH, tb.num, tb.den);
            int lr = avfilter_graph_create_filter(&logo_, avfilter_get_by_name("buffer"), "logo", logoArgs, nullptr, graph_);
            if (lr < 0) {
                char eb[128] = {0}; av_strerror(lr, eb, sizeof(eb));
                OH_LOG_ERROR(LOG_APP, "[plan] create logo failed rc=%{public}d err=%{public}s args=%{public}s",
                             lr, eb, logoArgs);
                return false;
            }
        }

        AVFilterContext *prev = main_;
        auto add = [&](AVFilterContext **ctx, const char *name, const char *args) -> bool {
            int cr = avfilter_graph_create_filter(ctx, avfilter_get_by_name(name), name, args, nullptr, graph_);
            if (cr < 0) {
                char eb[128] = {0}; av_strerror(cr, eb, sizeof(eb));
                OH_LOG_ERROR(LOG_APP, "[plan] create %{public}s failed rc=%{public}d err=%{public}s args=%{public}s",
                             name, cr, eb, args);
                return false;
            }
            int lr = avfilter_link(prev, 0, *ctx, 0);
            if (lr < 0) {
                char eb[128] = {0}; av_strerror(lr, eb, sizeof(eb));
                OH_LOG_ERROR(LOG_APP, "[plan] link %{public}s failed rc=%{public}d err=%{public}s", name, lr, eb);
                return false;
            }
            prev = *ctx;
            return true;
        };

        if (plan.trim) {
            OH_LOG_INFO(LOG_APP, "[plan] trim handled in C++ start=%.3f end=%.3f", plan.trimStart, plan.trimEnd);
        }
        if (plan.crop && plan.cropW > 0 && plan.cropH > 0) {
            char ca[160];
            const char *x = plan.cropX == INT_MIN ? "(in_w-out_w)/2" : "cropX";
            const char *y = plan.cropY == INT_MIN ? "(in_h-out_h)/2" : "cropY";
            if (plan.cropX == INT_MIN && plan.cropY == INT_MIN)
                snprintf(ca, sizeof(ca), "w=%d:h=%d:x=%s:y=%s", plan.cropW, plan.cropH, x, y);
            else
                snprintf(ca, sizeof(ca), "w=%d:h=%d:x=%d:y=%d",
                         plan.cropW, plan.cropH,
                         plan.cropX == INT_MIN ? (inW - plan.cropW) / 2 : plan.cropX,
                         plan.cropY == INT_MIN ? (inH - plan.cropH) / 2 : plan.cropY);
            if (!add(&crop_, "crop", ca)) return false;
        }
        char sc[64];
        snprintf(sc, sizeof(sc), "w=%d:h=%d", outW, outH);
        if (!add(&scale_, "scale", sc)) return false;

        if (plan.color) {
            if (plan.brightness != 0.0 || plan.saturation != 1.0) {
                char ha[96];
                snprintf(ha, sizeof(ha), "b=%.4f:s=%.4f", plan.brightness, plan.saturation);
                if (!add(&hue_, "hue", ha)) return false;
            }
            if (plan.contrast != 1.0) {
                const double c = plan.contrast < 0.01 ? 0.01 : plan.contrast;
                double lo = 0.5 - 0.5 / c;
                double hi = 0.5 + 0.5 / c;
                if (lo < 0.0) lo = 0.0;
                if (hi > 1.0) hi = 1.0;
                char la[256];
                snprintf(la, sizeof(la),
                         "rimin=%.4f:gimin=%.4f:bimin=%.4f:rimax=%.4f:gimax=%.4f:bimax=%.4f",
                         lo, lo, lo, hi, hi, hi);
                if (!add(&levels_, "colorlevels", la)) return false;
            }
            if (plan.temperature > 0) {
                char ta[64];
                snprintf(ta, sizeof(ta), "temperature=%d:mix=1", plan.temperature);
                if (!add(&temp_, "colortemperature", ta)) return false;
            }
        }

        if (hasLogo) {
            char oa[256];
            if (!plan.pipPath.empty()) {
                snprintf(oa, sizeof(oa), "x=%s:y=%s:enable=between(t,%.3f,%.3f)",
                         plan.pipX.c_str(), plan.pipY.c_str(), plan.pipEnableStart, plan.pipEnableEnd);
            } else {
                snprintf(oa, sizeof(oa), "x=%s:y=%s", plan.imageX.c_str(), plan.imageY.c_str());
            }
            if (!add(&overlay_, "overlay", oa)) return false;
            AVFilterContext *logoOut = logo_;
            if (!plan.pipPath.empty()) {
                if (avfilter_graph_create_filter(&logoScale_, avfilter_get_by_name("scale"), "pip_scale",
                                                 "w=320:h=180", nullptr, graph_) < 0) return false;
                if (avfilter_link(logo_, 0, logoScale_, 0) < 0) return false;
                logoOut = logoScale_;
            }
            if (avfilter_link(logoOut, 0, overlay_, 1) < 0) return false;
        }

        char sa[768];
        if (!plan.subtitlePath.empty()) {
            FILE *sf = fopen(plan.subtitlePath.c_str(), "rb");
            if (!sf) {
                OH_LOG_ERROR(LOG_APP, "[subs] missing file=%{public}s; skip subtitles",
                             plan.subtitlePath.c_str());
            } else {
                fclose(sf);
                std::string style = plan.subtitleStyle;
                const bool isSrt = plan.subtitlePath.size() >= 4 &&
                    (plan.subtitlePath.substr(plan.subtitlePath.size() - 4) == ".srt" ||
                     plan.subtitlePath.substr(plan.subtitlePath.size() - 4) == ".SRT");
                if (style.empty() && isSrt) {
                    style = "FontName=Source Han Sans CN";
                    OH_LOG_INFO(LOG_APP, "[subs] srt default font fallback=Source Han Sans CN");
                }
                if (style.find("FontName=") != std::string::npos) {
                    OH_LOG_INFO(LOG_APP, "[subs] explicit font style=%{public}s; libass fallback if unavailable",
                                style.c_str());
                }
                if (plan.fontsDir.empty()) OH_LOG_WARN(LOG_APP, "[subs] fontsdir empty");
                if (!plan.fontsDir.empty()) {
                    if (!style.empty()) {
                        std::string esc;
                        for (char ch : style) {
                            if (ch == ':') esc += "\\:";
                            else esc += ch;
                        }
                        snprintf(sa, sizeof(sa), "filename=%s:fontsdir=%s:force_style=%s",
                                 plan.subtitlePath.c_str(), plan.fontsDir.c_str(), esc.c_str());
                    } else
                        snprintf(sa, sizeof(sa), "filename=%s:fontsdir=%s",
                                 plan.subtitlePath.c_str(), plan.fontsDir.c_str());
                } else {
                    if (!style.empty()) {
                        std::string esc;
                        for (char ch : style) {
                            if (ch == ':') esc += "\\:";
                            else esc += ch;
                        }
                        snprintf(sa, sizeof(sa), "filename=%s:force_style=%s",
                                 plan.subtitlePath.c_str(), esc.c_str());
                    } else
                        snprintf(sa, sizeof(sa), "filename=%s", plan.subtitlePath.c_str());
                }
                if (!add(&subs_, "subtitles", sa)) return false;
                OH_LOG_INFO(LOG_APP, "[subs] filter=%{public}s", sa);
            }
        }

        char dt[512];
        if (!text.empty() && !fontPath.empty()) {
            snprintf(dt, sizeof(dt), "fontfile=%s:text='%s':x=%s:y=%s:fontsize=48:fontcolor=white",
                     fontPath.c_str(), EscapeText(text).c_str(), plan.textX.c_str(), plan.textY.c_str());
            if (!add(&draw_, "drawtext", dt)) return false;
        }
        if (!add(&fmt_, "format", "pix_fmts=nv12")) return false;
        if (avfilter_graph_create_filter(&sink_, avfilter_get_by_name("buffersink"), "out",
                                         nullptr, nullptr, graph_) < 0) return false;
        if (avfilter_link(prev, 0, sink_, 0) < 0) return false;
        int gr = avfilter_graph_config(graph_, nullptr);
        if (gr < 0) {
            char eb[128] = {0}; av_strerror(gr, eb, sizeof(eb));
            OH_LOG_ERROR(LOG_APP, "[plan] graph_config failed rc=%{public}d err=%{public}s", gr, eb);
            return false;
        }
        ready_ = true; return true;
    }
    int SendLogo(AVFrame *f) {
        if (!logo_) return -1;
        if (logoFrame_) av_frame_free(&logoFrame_);
        logoFrame_ = av_frame_clone(f);
        logoPts_ = 0;
        return logoFrame_ ? 0 : AVERROR(ENOMEM);
    }
    int Run(AVFrame *in, AVFrame *out) {
        if (!ready_) return -1;
        if (logoFrame_) {
            AVFrame *lf = av_frame_clone(logoFrame_);
            if (!lf) return AVERROR(ENOMEM);
            lf->pts = in->pts;
            int lr = av_buffersrc_add_frame_flags(logo_, lf, AV_BUFFERSRC_FLAG_KEEP_REF);
            av_frame_free(&lf);
            if (lr < 0) return lr;
        }
        int r = av_buffersrc_add_frame_flags(main_, in, AV_BUFFERSRC_FLAG_KEEP_REF);
        if (r < 0) return r;
        int sr = av_buffersink_get_frame(sink_, out);
        if (in->pts >= 4500 && in->pts <= 6000) {
            OH_LOG_INFO(LOG_APP, "[subs] in_pts=%{public}lld sink_ret=%{public}d",
                        (long long)in->pts, sr);
        }
        return sr;
    }
    int SendEOS() { return av_buffersrc_add_frame_flags(main_, nullptr, 0); }
    int Receive(AVFrame *out) { return av_buffersink_get_frame(sink_, out); }
private:
    AVFilterGraph *graph_ = nullptr;
    AVFilterContext *main_ = nullptr, *logo_ = nullptr, *overlay_ = nullptr, *scale_ = nullptr, *draw_ = nullptr, *fmt_ = nullptr, *sink_ = nullptr;
    AVFilterContext *trim_ = nullptr, *setpts_ = nullptr, *crop_ = nullptr, *hue_ = nullptr, *levels_ = nullptr, *temp_ = nullptr, *rotate_ = nullptr, *logoFmt_ = nullptr, *logoScale_ = nullptr, *subs_ = nullptr;
    AVFrame *logoFrame_ = nullptr;
    int64_t logoPts_ = 0;
    bool ready_ = false;
};
struct OutPkt {
    AVPacket *pkt = nullptr;
    int stream = 0;
    double when = 0;
    AVRational tb{1, 1};
};
std::mutex gStatusMutex;
std::string gStatusJson = "{\"state\":0}";

void SetStatus(int state, const std::string &json) {
    std::lock_guard<std::mutex> lock(gStatusMutex);
    gStatusJson = json;
    (void)state;
}

void ScaleToNv12(const AVFrame *src, AVFrame *dst) {
    const int sw = src->width, sh = src->height;
    const int dw = dst->width, dh = dst->height;
    if (src->format != AV_PIX_FMT_YUV420P && src->format != AV_PIX_FMT_YUVJ420P) {
        SwsContext *sws = sws_getContext(sw, sh, (AVPixelFormat)src->format,
                                         dw, dh, AV_PIX_FMT_NV12,
                                         SWS_BILINEAR, nullptr, nullptr, nullptr);
        if (sws) {
            sws_scale(sws, src->data, src->linesize, 0, sh, dst->data, dst->linesize);
            sws_freeContext(sws);
        }
        return;
    }
    const int ys = dst->linesize[0], us = dst->linesize[1];
    uint8_t *dy = dst->data[0];
    uint8_t *duv = dst->data[1];
    for (int y = 0; y < dh; ++y) {
        const int sy = y * sh / dh;
        const uint8_t *s = src->data[0] + (size_t)sy * src->linesize[0];
        uint8_t *d = dy + (size_t)y * ys;
        for (int x = 0; x < dw; ++x) d[x] = s[x * sw / dw];
    }
    for (int y = 0; y < dh / 2; ++y) {
        const int sy = y * (sh / 2) / (dh / 2);
        const uint8_t *su = src->data[1] + (size_t)sy * src->linesize[1];
        const uint8_t *sv = src->data[2] + (size_t)sy * src->linesize[2];
        uint8_t *d = duv + (size_t)y * us;
        for (int x = 0; x < dw / 2; ++x) {
            const int sx = x * (sw / 2) / (dw / 2);
            d[x * 2] = su[sx];
            d[x * 2 + 1] = sv[sx];
        }
    }
}
static int MuxDirectAvi(std::vector<OutPkt> &packets, AVCodecContext *venc,
                        AVCodecContext *aenc, const std::string &dstPath,
                        double speed, int64_t *muxedFrames) {
    AVFormatContext *out = nullptr;
    if (avformat_alloc_output_context2(&out, nullptr, "avi", dstPath.c_str()) < 0) return -1;
    AVStream *vst = nullptr, *ast = nullptr;
    if (venc) {
        vst = avformat_new_stream(out, nullptr);
        if (!vst || avcodec_parameters_from_context(vst->codecpar, venc) < 0) return -2;
        vst->time_base = venc->time_base;
        vst->codecpar->codec_tag = 0;
    }
    if (aenc) {
        ast = avformat_new_stream(out, nullptr);
        if (!ast || avcodec_parameters_from_context(ast->codecpar, aenc) < 0) return -3;
        ast->time_base = aenc->time_base;
        ast->codecpar->codec_tag = 0;
    }
    if (avio_open(&out->pb, dstPath.c_str(), AVIO_FLAG_WRITE) < 0) return -4;
    int hdr = avformat_write_header(out, nullptr);
    if (hdr < 0) {
        char e[AV_ERROR_MAX_STRING_SIZE] = {0};
        av_strerror(hdr, e, sizeof(e));
        OH_LOG_ERROR(LOG_APP, "[vtrans] AVI header failed: %{public}s", e);
        avio_closep(&out->pb);
        avformat_free_context(out);
        return -5;
    }
    std::sort(packets.begin(), packets.end(),
              [](const OutPkt &a, const OutPkt &b) { return a.when < b.when; });
    int64_t lastVideoDts = -1;
    for (auto &p : packets) {
        AVStream *st = p.stream == 0 ? vst : ast;
        if (!st) { av_packet_free(&p.pkt); continue; }
        av_packet_rescale_ts(p.pkt, p.tb, st->time_base);
        if (p.stream == 0 && speed > 0.0 && speed != 1.0) {
            const AVRational sp = av_d2q(speed, 1000);
            p.pkt->pts = av_rescale_q(p.pkt->pts, AVRational{sp.den, sp.num}, AVRational{1, 1});
            p.pkt->dts = av_rescale_q(p.pkt->dts, AVRational{sp.den, sp.num}, AVRational{1, 1});
            p.pkt->duration = av_rescale_q(p.pkt->duration, AVRational{sp.den, sp.num}, AVRational{1, 1});
        }
        if (p.stream == 0) {
            if (p.pkt->dts <= lastVideoDts) p.pkt->dts = lastVideoDts + 1;
            lastVideoDts = p.pkt->dts;
        }
        p.pkt->stream_index = st->index;
        p.pkt->pos = -1;
        int wr = av_interleaved_write_frame(out, p.pkt);
        if (wr < 0) {
            char e[AV_ERROR_MAX_STRING_SIZE] = {0};
            av_strerror(wr, e, sizeof(e));
            OH_LOG_ERROR(LOG_APP, "[vtrans] AVI write failed stream=%{public}d: %{public}s",
                         p.stream, e);
            av_packet_free(&p.pkt);
            av_write_trailer(out);
            avio_closep(&out->pb);
            avformat_free_context(out);
            return -6;
        }
        if (p.stream == 0 && muxedFrames) (*muxedFrames)++;
        av_packet_free(&p.pkt);
    }
    packets.clear();
    av_write_trailer(out);
    avio_closep(&out->pb);
    avformat_free_context(out);
    return 0;
}

static int MuxTsThenMp4(std::vector<OutPkt> &packets, AVCodecContext *venc,
                        AVCodecContext *aenc, const std::string &dstPath,
                        const std::string &container, double speed,
                        int64_t *muxedFrames) {
    if (container == "avi") {
        return MuxDirectAvi(packets, venc, aenc, dstPath, speed, muxedFrames);
    }
    if (muxedFrames) *muxedFrames = 0;
    const std::string tsPath = dstPath + ".ts";
    AVFormatContext *ts = nullptr;
    if (avformat_alloc_output_context2(&ts, nullptr, "mpegts", tsPath.c_str()) < 0) return -1;
    AVStream *vst = nullptr, *ast = nullptr;
    if (venc) {
        vst = avformat_new_stream(ts, nullptr);
        avcodec_parameters_from_context(vst->codecpar, venc);
        vst->time_base = AVRational{1, 90000};  // TS 标准时间基
        vst->codecpar->codec_tag = 0;
        OH_LOG_INFO(LOG_APP, "[vtrans] ts video codec=%{public}d extradata=%{public}d",
                    (int)vst->codecpar->codec_id, vst->codecpar->extradata_size);
        if (venc->extradata && venc->extradata_size > 0 &&
            vst->codecpar->extradata == nullptr) {
            vst->codecpar->extradata = (uint8_t *)av_mallocz(
                venc->extradata_size + AV_INPUT_BUFFER_PADDING_SIZE);
            if (vst->codecpar->extradata) {
                memcpy(vst->codecpar->extradata, venc->extradata, venc->extradata_size);
                vst->codecpar->extradata_size = venc->extradata_size;
            }
        }
    }
    if (aenc) {
        ast = avformat_new_stream(ts, nullptr);
        avcodec_parameters_from_context(ast->codecpar, aenc);
        ast->time_base = aenc->time_base;
    }
    if (avio_open(&ts->pb, tsPath.c_str(), AVIO_FLAG_WRITE) < 0 ||
        avformat_write_header(ts, nullptr) < 0) {
        avformat_free_context(ts);
        return -2;
    }
    std::sort(packets.begin(), packets.end(),
              [](const OutPkt &a, const OutPkt &b) { return a.when < b.when; });
    int64_t lastVideoDts = -1;
    int videoLog = 0;
    for (auto &p : packets) {
        AVStream *st = p.stream == 0 ? vst : ast;
        if (!st) { av_packet_free(&p.pkt); continue; }
        av_packet_rescale_ts(p.pkt, p.tb, st->time_base);
        if (p.stream == 0 && speed > 0.0 && speed != 1.0) {
            const AVRational sp = av_d2q(speed, 1000);
            p.pkt->pts = av_rescale_q(p.pkt->pts, AVRational{sp.den, sp.num}, AVRational{1, 1});
            p.pkt->dts = av_rescale_q(p.pkt->dts, AVRational{sp.den, sp.num}, AVRational{1, 1});
            p.pkt->duration = av_rescale_q(p.pkt->duration, AVRational{sp.den, sp.num}, AVRational{1, 1});
        }
        p.pkt->stream_index = st->index;
        p.pkt->pos = -1;
        if (p.stream == 0) {
            if (p.pkt->dts <= lastVideoDts) p.pkt->dts = lastVideoDts + 1;
            if (p.pkt->dts <= lastVideoDts)
                OH_LOG_WARN(LOG_APP, "[vtrans] DTS regress last=%{public}lld now=%{public}lld",
                            (long long)lastVideoDts, (long long)p.pkt->dts);
            lastVideoDts = p.pkt->dts;
        }
        int ret = av_interleaved_write_frame(ts, p.pkt);
        if (p.stream == 0 && videoLog < 6) {
            char e[AV_ERROR_MAX_STRING_SIZE] = {0};
            av_strerror(ret, e, sizeof(e));
            OH_LOG_INFO(LOG_APP, "[vtrans] ts pkt pts=%{public}lld dts=%{public}lld size=%{public}d key=%{public}d ret=%{public}d %{public}s",
                        (long long)p.pkt->pts, (long long)p.pkt->dts, p.pkt->size,
                        (p.pkt->flags & AV_PKT_FLAG_KEY) ? 1 : 0, ret, e);
            videoLog++;
        } else if (ret < 0) {
            char e[AV_ERROR_MAX_STRING_SIZE] = {0};
            av_strerror(ret, e, sizeof(e));
            OH_LOG_ERROR(LOG_APP, "[vtrans] ts write ret=%{public}d %{public}s", ret, e);
        }
        av_packet_free(&p.pkt);
    }
    packets.clear();
    av_write_trailer(ts);
    avio_closep(&ts->pb);
    avformat_free_context(ts);

    // remux: TS -> MP4，-c copy 等价，由 FFmpeg 提取 extradata/转 AVCC
    AVFormatContext *in = nullptr, *out = nullptr;
    if (avformat_open_input(&in, tsPath.c_str(), nullptr, nullptr) < 0) return -3;
    if (avformat_find_stream_info(in, nullptr) < 0) { avformat_close_input(&in); return -4; }
    if (avformat_alloc_output_context2(&out, nullptr, container.c_str(), dstPath.c_str()) < 0) {
        avformat_close_input(&in); return -5;
    }
    int vmap[8], amap[8];
    for (int i = 0; i < 8; ++i) { vmap[i] = -1; amap[i] = -1; }
    for (unsigned i = 0; i < in->nb_streams && i < 8; ++i) {
        AVStream *src = in->streams[i];
        if (src->codecpar->codec_type != AVMEDIA_TYPE_VIDEO &&
            src->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) continue;
        AVStream *dst = avformat_new_stream(out, nullptr);
        avcodec_parameters_copy(dst->codecpar, src->codecpar);
        dst->time_base = src->time_base;
        dst->codecpar->codec_tag = 0;
        if (src->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) vmap[i] = dst->index;
        else amap[i] = dst->index;
    }
    if (avio_open(&out->pb, dstPath.c_str(), AVIO_FLAG_WRITE) < 0 ||
        avformat_write_header(out, nullptr) < 0) {
        avio_closep(&out->pb); avformat_free_context(out); avformat_close_input(&in); return -6;
    }
    AVPacket *pkt = av_packet_alloc();
    int written = 0;
    while (av_read_frame(in, pkt) >= 0) {
        if (pkt->stream_index >= 0 && pkt->stream_index < 8 &&
            (vmap[pkt->stream_index] >= 0 || amap[pkt->stream_index] >= 0)) {
            AVStream *src = in->streams[pkt->stream_index];
            AVStream *dst = out->streams[vmap[pkt->stream_index] >= 0
                                             ? vmap[pkt->stream_index] : amap[pkt->stream_index]];
            av_packet_rescale_ts(pkt, src->time_base, dst->time_base);
            pkt->stream_index = dst->index;
            pkt->pos = -1;
            int wret = av_interleaved_write_frame(out, pkt);
            if (wret >= 0 && dst->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && muxedFrames) {
                (*muxedFrames)++;
            }
            written++;
        }
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);
    av_write_trailer(out);
    avio_closep(&out->pb);
    avformat_free_context(out);
    avformat_close_input(&in);
    OH_LOG_INFO(LOG_APP, "[vtrans] remux packets=%{public}d", written);
    return written > 0 ? 0 : -7;
}

int TranscodeGif(const std::string &srcPath, const std::string &dstPath, std::string *result) {
    AVFormatContext *inFmt = nullptr, *outFmt = nullptr;
    AVCodecContext *dec = nullptr, *enc = nullptr;
    AVFilterGraph *graph = nullptr;
    AVFilterContext *bufSrc = nullptr, *bufSink = nullptr;
    AVFilterInOut *inputs = nullptr, *outputs = nullptr;
    AVPacket *pkt = nullptr;
    AVFrame *frame = nullptr;
    int ret = -1;
    auto fail = [&](const char *msg) {
        OH_LOG_ERROR(LOG_APP, "[gif] %{public}s", msg);
        if (result) *result = std::string("{\"error\":\"") + msg + "\"}";
        SetStatus(3, std::string("{\"state\":3,\"stage\":13,\"error\":\"") + msg + "\"}");
        return ret;
    };
    if (avformat_open_input(&inFmt, srcPath.c_str(), nullptr, nullptr) < 0 ||
        avformat_find_stream_info(inFmt, nullptr) < 0) {
        ret = -1;
        fail("open input failed");
        return ret;
    }
    int vidx = av_find_best_stream(inFmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (vidx < 0) { ret = -2; fail("no video stream"); return ret; }
    {
        const AVCodec *d = avcodec_find_decoder(inFmt->streams[vidx]->codecpar->codec_id);
        if (!d) { ret = -3; fail("no decoder"); return ret; }
        dec = avcodec_alloc_context3(d);
        if (!dec || avcodec_parameters_to_context(dec, inFmt->streams[vidx]->codecpar) < 0 ||
            avcodec_open2(dec, d, nullptr) < 0) { ret = -4; fail("open decoder failed"); return ret; }
        char args[256];
        snprintf(args, sizeof(args), "video_size=%dx%d:pix_fmt=%d:time_base=%d/%d",
                 dec->width, dec->height, (int)dec->pix_fmt,
                 inFmt->streams[vidx]->time_base.num, inFmt->streams[vidx]->time_base.den);
        graph = avfilter_graph_alloc();
        if (!graph ||
            avfilter_graph_create_filter(&bufSrc, avfilter_get_by_name("buffer"), "in", args, nullptr, graph) < 0 ||
            avfilter_graph_create_filter(&bufSink, avfilter_get_by_name("buffersink"), "out", nullptr, nullptr, graph) < 0) {
            ret = -5; fail("create gif graph failed"); return ret;
        }
        AVFilterContext *scaleCtx = nullptr, *fmtCtx = nullptr, *splitCtx = nullptr;
        AVFilterContext *pgenCtx = nullptr, *puseCtx = nullptr, *outFmtCtx = nullptr;
        int setup = 0;
        if (avfilter_graph_create_filter(&scaleCtx, avfilter_get_by_name("scale"), "scale",
                                         "640:-1", nullptr, graph) < 0) setup = -1;
        if (!setup && avfilter_graph_create_filter(&fmtCtx, avfilter_get_by_name("format"), "fmt",
                                         "pix_fmts=rgb24", nullptr, graph) < 0) setup = -2;
        if (!setup && avfilter_graph_create_filter(&splitCtx, avfilter_get_by_name("split"), "split",
                                         "2", nullptr, graph) < 0) setup = -3;
        if (!setup && avfilter_graph_create_filter(&pgenCtx, avfilter_get_by_name("palettegen"), "pgen",
                                         "stats_mode=full", nullptr, graph) < 0) setup = -4;
        if (!setup && avfilter_graph_create_filter(&puseCtx, avfilter_get_by_name("paletteuse"), "puse",
                                         nullptr, nullptr, graph) < 0) setup = -5;
        if (!setup && avfilter_graph_create_filter(&outFmtCtx, avfilter_get_by_name("format"), "outfmt",
                                         "pix_fmts=pal8", nullptr, graph) < 0) setup = -6;
        if (!setup && avfilter_link(bufSrc, 0, scaleCtx, 0) < 0) setup = -7;
        if (!setup && avfilter_link(scaleCtx, 0, fmtCtx, 0) < 0) setup = -8;
        if (!setup && avfilter_link(fmtCtx, 0, splitCtx, 0) < 0) setup = -9;
        if (!setup && avfilter_link(splitCtx, 0, puseCtx, 0) < 0) setup = -10;
        if (!setup && avfilter_link(splitCtx, 1, pgenCtx, 0) < 0) setup = -11;
        if (!setup && avfilter_link(pgenCtx, 0, puseCtx, 1) < 0) setup = -12;
        if (!setup && avfilter_link(puseCtx, 0, outFmtCtx, 0) < 0) setup = -13;
        if (!setup && avfilter_link(outFmtCtx, 0, bufSink, 0) < 0) setup = -14;
        if (setup < 0) {
            OH_LOG_ERROR(LOG_APP, "[gif] graph setup step failed: %{public}d", setup);
            ret = -6; fail("palette graph setup failed"); return ret;
        }
        int cfg = avfilter_graph_config(graph, nullptr);
        if (cfg < 0) {
            char ge[AV_ERROR_MAX_STRING_SIZE] = {0};
            av_strerror(cfg, ge, sizeof(ge));
            OH_LOG_ERROR(LOG_APP, "[gif] config failed: %{public}s", ge);
            ret = cfg; fail("palette graph config failed"); return ret;
        }
        const AVCodec *e = avcodec_find_encoder(AV_CODEC_ID_GIF);
        if (!e) { ret = -7; fail("no gif encoder"); return ret; }
        enc = avcodec_alloc_context3(e);
        enc->width = 640;
        enc->height = dec->height * 640 / (dec->width > 0 ? dec->width : 640) & ~1;
        if (enc->height <= 0) enc->height = dec->height;
        enc->time_base = AVRational{1, 24};
        enc->framerate = AVRational{24, 1};
        enc->pix_fmt = (AVPixelFormat)av_buffersink_get_format(bufSink);
        if (enc->pix_fmt == AV_PIX_FMT_NONE) enc->pix_fmt = AV_PIX_FMT_PAL8;
        if (avcodec_open2(enc, e, nullptr) < 0 ||
            avformat_alloc_output_context2(&outFmt, nullptr, "gif", dstPath.c_str()) < 0) {
            ret = -8; fail("open gif encoder/output failed"); return ret;
        }
        AVStream *st = avformat_new_stream(outFmt, nullptr);
        avcodec_parameters_from_context(st->codecpar, enc);
        st->time_base = enc->time_base;
        if (avio_open(&outFmt->pb, dstPath.c_str(), AVIO_FLAG_WRITE) < 0 ||
            avformat_write_header(outFmt, nullptr) < 0) {
            ret = -9; fail("write gif header failed"); return ret;
        }
        pkt = av_packet_alloc();
        frame = av_frame_alloc();
        if (!pkt || !frame) { ret = -10; fail("alloc gif packet failed"); return ret; }
        int64_t lastPts = 0;
        auto drain = [&]() -> bool {
            for (;;) {
                int r = av_buffersink_get_frame(bufSink, frame);
                if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) return true;
                if (r < 0) return false;
                frame->pts = lastPts++;
                if (avcodec_send_frame(enc, frame) < 0) { av_frame_unref(frame); return false; }
                for (;;) {
                    int er = avcodec_receive_packet(enc, pkt);
                    if (er == AVERROR(EAGAIN) || er == AVERROR_EOF) break;
                    if (er < 0) { av_frame_unref(frame); return false; }
                    pkt->stream_index = st->index;
                    av_packet_rescale_ts(pkt, enc->time_base, st->time_base);
                    pkt->pos = -1;
                    if (av_interleaved_write_frame(outFmt, pkt) < 0) { av_frame_unref(frame); return false; }
                    av_packet_unref(pkt);
                }
                av_frame_unref(frame);
            }
        };
        while (av_read_frame(inFmt, pkt) >= 0) {
            if (pkt->stream_index == vidx) {
                if (avcodec_send_packet(dec, pkt) == 0) {
                    while (avcodec_receive_frame(dec, frame) == 0) {
                        if (av_buffersrc_add_frame_flags(bufSrc, frame, 0) < 0 ||
                            !drain()) { av_packet_unref(pkt); ret = -11; fail("gif filter failed"); return ret; }
                        av_frame_unref(frame);
                    }
                }
            }
            av_packet_unref(pkt);
        }
        avcodec_send_packet(dec, nullptr);
        while (avcodec_receive_frame(dec, frame) == 0) {
            if (av_buffersrc_add_frame_flags(bufSrc, frame, 0) < 0 || !drain()) {
                ret = -12; fail("gif drain failed"); return ret;
            }
            av_frame_unref(frame);
        }
        if (av_buffersrc_add_frame_flags(bufSrc, nullptr, 0) < 0 || !drain()) {
            ret = -13; fail("gif eos failed"); return ret;
        }
        av_write_trailer(outFmt);
        if (result) *result = "{\"state\":\"done\",\"format\":\"gif\"}";
        SetStatus(2, "{\"state\":2}");
        ret = 0;
    }
done:
    if (frame) av_frame_free(&frame);
    if (pkt) av_packet_free(&pkt);
    if (inputs) avfilter_inout_free(&inputs);
    if (outputs) avfilter_inout_free(&outputs);
    if (graph) avfilter_graph_free(&graph);
    if (enc) avcodec_free_context(&enc);
    if (dec) avcodec_free_context(&dec);
    if (outFmt) { if (outFmt->pb) avio_closep(&outFmt->pb); avformat_free_context(outFmt); }
    if (inFmt) avformat_close_input(&inFmt);
    return ret;
}
}  // namespace

std::string VideoTranscodeWarningsJson(const std::string &optionsJson) {
    return BuildWarningsJson(optionsJson);
}

int ExtractSubtitle(const std::string &srcPath, const std::string &dstPath,
                    const std::string &optionsJson, std::string *result) {
    AVFormatContext *in = nullptr, *out = nullptr;
    AVPacket *pkt = nullptr;
    int ret = -1;
    auto finish = [&](const std::string &msg) {
        if (result) *result = msg;
        if (pkt) av_packet_free(&pkt);
        if (out) {
            if (out->pb) avio_closep(&out->pb);
            avformat_free_context(out);
        }
        if (in) avformat_close_input(&in);
        return ret;
    };
    if (OpenInputWithPolicy(&in, srcPath, srcPath.find("://") != std::string::npos ? InputPolicy::NetworkPlay : InputPolicy::LocalFile, nullptr) != 0 ||
        avformat_find_stream_info(in, nullptr) < 0) {
        ret = -2;
        return finish("{\"error\":\"open input failed\"}");
    }
    int trackIndex = -1;
    std::string fmtOption;
    if (!optionsJson.empty()) {
        trackIndex = (int)JsonNum(optionsJson, "trackIndex", -1);
        fmtOption = JsonStr(optionsJson, "format", "");
    }
    int sidx = trackIndex >= 0 && trackIndex < (int)in->nb_streams
        ? trackIndex : av_find_best_stream(in, AVMEDIA_TYPE_SUBTITLE, -1, -1, nullptr, 0);
    if (sidx < 0) {
        ret = -3;
        return finish("{\"error\":\"no subtitle stream\"}");
    }
    const char *fmt = nullptr;
    if (fmtOption == "ass" || fmtOption == "srt") fmt = fmtOption == "ass" ? "ass" : "srt";
    else if (dstPath.size() >= 4 && dstPath.substr(dstPath.size() - 4) == ".ass") fmt = "ass";
    else if (dstPath.size() >= 4 && dstPath.substr(dstPath.size() - 4) == ".srt") fmt = "srt";
    if (!fmt) {
        ret = -4;
        return finish("{\"error\":\"dst must be .srt or .ass\"}");
    }
    if (avformat_alloc_output_context2(&out, nullptr, fmt, dstPath.c_str()) < 0) {
        ret = -5;
        return finish("{\"error\":\"alloc output failed\"}");
    }
    AVStream *os = avformat_new_stream(out, nullptr);
    if (!os || avcodec_parameters_copy(os->codecpar, in->streams[sidx]->codecpar) < 0) {
        ret = -6;
        return finish("{\"error\":\"copy subtitle codecpar failed\"}");
    }
    os->codecpar->codec_tag = 0;
    os->time_base = in->streams[sidx]->time_base;
    if (avio_open(&out->pb, dstPath.c_str(), AVIO_FLAG_WRITE) < 0 ||
        avformat_write_header(out, nullptr) < 0) {
        ret = -7;
        return finish("{\"error\":\"open output failed\"}");
    }
    pkt = av_packet_alloc();
    while (av_read_frame(in, pkt) >= 0) {
        if (pkt->stream_index != sidx) {
            av_packet_unref(pkt);
            continue;
        }
        av_packet_rescale_ts(pkt, in->streams[sidx]->time_base, os->time_base);
        pkt->stream_index = os->index;
        pkt->pos = -1;
        if (av_interleaved_write_frame(out, pkt) < 0) {
            ret = -8;
            return finish("{\"error\":\"subtitle write failed\"}");
        }
        av_packet_unref(pkt);
    }
    av_write_trailer(out);
    ret = 0;
    if (result) {
        *result = "{\"state\":\"done\",\"stream\":" + std::to_string(sidx) +
                  ",\"codec\":" + std::to_string((int)in->streams[sidx]->codecpar->codec_id) + "}";
    }
    if (pkt) av_packet_free(&pkt);
    if (out) {
        if (out->pb) avio_closep(&out->pb);
        avformat_free_context(out);
    }
    if (in) avformat_close_input(&in);
    return ret;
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

std::string VideoTranscodeStatusJson() {
    std::lock_guard<std::mutex> lock(gStatusMutex);
    return gStatusJson;
}

int ImageProbe(const std::string &path, std::string *result) {
    std::string err;
    AVFrame *f = LoadImageToFrame(path, &err);
    if (!f) { *result = err; return -1; }
    *result = "{\"w\":" + std::to_string(f->width) + ",\"h\":" + std::to_string(f->height) + "}";
    av_frame_free(&f);
    return 0;
}

int VideoTranscode(const std::string &srcPath, const std::string &dstPath,
                   const std::string &format, const std::string &resolution,
                   float volume, const std::string &imagePath, const std::string &optionsJson,
                   std::string *result) {
    static bool networkInit = false;
    if (!networkInit) {
        avformat_network_init();
        networkInit = true;
    }
    SetStatus(1, "{\"state\":1}");
    OH_LOG_INFO(LOG_APP, "[M4.6_BUILD_VER] Native Res=%{public}s scale_enabled=1", resolution.c_str());
    const bool watermark = format.rfind("watermark|", 0) == 0;
    std::string wmText = "FFmpeg-ohos", wmPosition = "top-left", wmColor = "white";
    std::string fontPath;
    int wmFontSize = 48;
    int wmAlpha = 100;
    bool wmBold = false;
    if (watermark) {
        std::string rest = format.substr(10);
        std::vector<std::string> parts;
        size_t start = 0;
        while (true) {
            size_t pos = rest.find('|', start);
            parts.push_back(rest.substr(start, pos == std::string::npos ? std::string::npos : pos - start));
            if (pos == std::string::npos) break;
            start = pos + 1;
        }
        if (parts.size() >= 7) {
            wmText = parts[0];
            wmPosition = parts[1];
            wmFontSize = atoi(parts[2].c_str());
            if (wmFontSize < 8) wmFontSize = 8;
            wmColor = parts[3];
            fontPath = parts[4];
            wmAlpha = atoi(parts[5].c_str());
            if (wmAlpha < 0) wmAlpha = 0;
            if (wmAlpha > 100) wmAlpha = 100;
            wmBold = (parts[6] == "1");
        } else if (parts.size() >= 5) {
            wmText = parts[0];
            wmPosition = parts[1];
            wmFontSize = atoi(parts[2].c_str());
            if (wmFontSize < 8) wmFontSize = 8;
            wmColor = parts[3];
            fontPath = parts[4];
        } else {
            fontPath = rest;
        }
    }
    const std::string realFormat = watermark ? "mp4" : format;
    const bool hevc = (realFormat == "hevc" || realFormat == "h265");
    const bool flv = (realFormat == "flv");
    const bool avi = (realFormat == "avi");
    const bool networkInput = srcPath.find("://") != std::string::npos;
    const std::string container = (realFormat == "mkv") ? "matroska"
        : (flv ? "flv" : (avi ? "avi" : "mp4"));
    if (realFormat == "gif") {
        return TranscodeGif(srcPath, dstPath, result);
    }
    VideoPlan plan = ParseVideoPlan(optionsJson);
    OH_LOG_INFO(LOG_APP, "[plan] json=%{public}s trim=%{public}d [%.3f,%.3f] crop=%{public}d %{public}dx%{public}d color=%{public}d b=%.2f c=%.2f s=%.2f temp=%{public}d rotate=%{public}d speed=%.2f atempo=%.2f",
                optionsJson.c_str(), plan.trim ? 1 : 0, plan.trimStart, plan.trimEnd,
                plan.crop ? 1 : 0, plan.cropW, plan.cropH, plan.color ? 1 : 0,
                plan.brightness, plan.contrast, plan.saturation, plan.temperature,
                plan.rotate, plan.speed, plan.audioTempo);
    OH_LOG_INFO(LOG_APP, "[vtrans] stage=0 start");
    AVFormatContext *in = nullptr, *out = nullptr;
    AVCodecContext *vdec = nullptr, *venc = nullptr, *adec = nullptr, *aenc = nullptr;
    SwrContext *swr = nullptr;
    AVFrame *frame = nullptr, *nv = nullptr;
    AVPacket *pkt = nullptr;
    std::vector<OutPkt> packets;
    std::vector<float> pcm;
    int frames = 0, vpackets = 0, apackets = 0;
int64_t decodedFrames = 0, trimmedFrames = 0, filteredFrames = 0;
int64_t encodedFrames = 0, muxedFrames = 0;
    int failed = 0;
    if (hevc) {
        OH_AVCapability *hw = OH_AVCodec_GetCapabilityByCategory(
            OH_AVCODEC_MIMETYPE_VIDEO_HEVC, true, HARDWARE);
        OH_AVCapability *sw = OH_AVCodec_GetCapabilityByCategory(
            OH_AVCODEC_MIMETYPE_VIDEO_HEVC, true, SOFTWARE);
        OH_LOG_INFO(LOG_APP, "[vtrans] hevc encoder hw=%{public}p sw=%{public}p hwName=%{public}s swName=%{public}s",
                    hw, sw, hw ? OH_AVCapability_GetName(hw) : "null",
                    sw ? OH_AVCapability_GetName(sw) : "null");
        if (!hw && !sw) {
            SetStatus(3, "{\"state\":3,\"code\":\"E_NOT_SUPPORTED\"}");
            if (result) *result = "{\"state\":3,\"code\":\"E_NOT_SUPPORTED\",\"message\":\"HEVC encoder not supported\"}";
            return -1;
        }
    }

    try {
        AVDictionary *inputOpts = nullptr;
    av_dict_set(&inputOpts, "timeout", "5000000", 0);
    av_dict_set(&inputOpts, "rw_timeout", "5000000", 0);
    av_dict_set(&inputOpts, "seekable", "0", 0);
    av_dict_set(&inputOpts, "probesize", "32768", 0);
    av_dict_set(&inputOpts, "analyzeduration", "0", 0);
    if (avformat_open_input(&in, srcPath.c_str(), nullptr, &inputOpts) != 0) {
        char err[AV_ERROR_MAX_STRING_SIZE] = {0};
        av_strerror(AVERROR(EIO), err, sizeof(err));
        OH_LOG_ERROR(LOG_APP, "[vtrans] open input failed: %{public}s", srcPath.c_str());
        failed = 1;
    }
    av_dict_free(&inputOpts);
        if (!failed && avformat_find_stream_info(in, nullptr) < 0) failed = 2;
        int vidx = failed ? -1 : av_find_best_stream(in, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        int aidx = (failed || networkInput) ? -1 : av_find_best_stream(in, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);

        // ---- audio ----
        if (!failed && aidx >= 0) {
            OH_LOG_INFO(LOG_APP, "[vtrans] stage=8 audio decode");
            AVCodecParameters *par = in->streams[aidx]->codecpar;
            const AVCodec *d = avcodec_find_decoder(par->codec_id);
            adec = avcodec_alloc_context3(d);
            if (!d || !adec || avcodec_parameters_to_context(adec, par) < 0 ||
                avcodec_open2(adec, d, nullptr) < 0) failed = 8;
            AVChannelLayout inLayout{}, outLayout{};
            if (!failed) {
                av_channel_layout_copy(&inLayout, &adec->ch_layout);
                av_channel_layout_default(&outLayout, 2);
                if (swr_alloc_set_opts2(&swr, &outLayout, AV_SAMPLE_FMT_FLT, 48000,
                                        &inLayout, adec->sample_fmt, adec->sample_rate,
                                        0, nullptr) < 0 || swr_init(swr) < 0) failed = 9;
                av_channel_layout_uninit(&inLayout);
                av_channel_layout_uninit(&outLayout);
            }
            if (!failed) {
                frame = av_frame_alloc();
                pkt = av_packet_alloc();
                while (av_read_frame(in, pkt) >= 0) {
                    if (pkt->stream_index != aidx) { av_packet_unref(pkt); continue; }
                    if (avcodec_send_packet(adec, pkt) == 0) {
                        while (avcodec_receive_frame(adec, frame) == 0) {
                            const int maxOut = swr_get_out_samples(swr, frame->nb_samples);
                            const int base = (int)pcm.size();
                            pcm.resize(base + (size_t)maxOut * 2);
                            uint8_t *o[1] = {(uint8_t *)(pcm.data() + base)};
                            const int got = swr_convert(swr, o, maxOut,
                                                        (const uint8_t **)frame->extended_data,
                                                        frame->nb_samples);
                            pcm.resize(base + (got > 0 ? (size_t)got * 2 : 0));
                        }
                    }
                    av_packet_unref(pkt);
                }
                av_frame_free(&frame);
                av_packet_free(&pkt);
            }
            float pcmGain = volume;
            if (!failed) {
                const bool audioPlanActive = plan.trim || plan.audioTempo != 1.0 ||
                                             plan.freqShift != 0 || plan.echo || volume != 1.0f;
                if (audioPlanActive) {
                    AudioFilterGraph ag;
                    if (ag.Init(plan, volume)) {
                        std::vector<float> filtered;
                        ag.Feed(pcm.data(), (int)(pcm.size() / 2), &filtered);
                        ag.Flush(&filtered);
                        pcm.swap(filtered);
                        pcmGain = 1.0f;
                    } else {
                        OH_LOG_ERROR(LOG_APP, "[audio] filter graph init failed, fallback");
                    }
                }
                if (!plan.pipPath.empty()) {
                    std::vector<float> pipPcm;
                    if (DecodeAudioToFloat(plan.pipPath, &pipPcm)) {
                        AudioMixGraph mix;
                        if (mix.Init((float)plan.mainVol, (float)plan.pipVol)) {
                            std::vector<float> mixed;
                            if (mix.Process(pcm, pipPcm, &mixed) && !mixed.empty()) {
                                pcm.swap(mixed);
                                pcmGain = 1.0f;
                            }
                        }
                    } else {
                        OH_LOG_WARN(LOG_APP, "[amix] pip has no decodable audio: %{public}s", plan.pipPath.c_str());
                    }
                }
                const bool pcmAudio = (container == "avi");
                const AVCodec *ae = avcodec_find_encoder(pcmAudio ? AV_CODEC_ID_PCM_S16LE : AV_CODEC_ID_AAC);
                aenc = avcodec_alloc_context3(ae);
                aenc->sample_rate = 48000;
                av_channel_layout_default(&aenc->ch_layout, 2);
                aenc->sample_fmt = pcmAudio ? AV_SAMPLE_FMT_S16 : AV_SAMPLE_FMT_FLTP;
                aenc->bit_rate = pcmAudio ? 0 : 128000;
                aenc->time_base = AVRational{1, 48000};
                if (!ae || avcodec_open2(aenc, ae, nullptr) < 0) failed = 10;
            }
            if (!failed) {
                OH_LOG_INFO(LOG_APP, "[vtrans] stage=9 aac encode samples=%{public}d",
                            (int)(pcm.size() / 2));
                const int fs = aenc->frame_size > 0 ? aenc->frame_size : 1024;
                AVFrame *af = av_frame_alloc();
                af->format = aenc->sample_fmt;
                af->sample_rate = 48000;
                av_channel_layout_copy(&af->ch_layout, &aenc->ch_layout);
                af->nb_samples = fs;
                av_frame_get_buffer(af, 0);
                pkt = av_packet_alloc();
                int64_t pos = 0;
                const int total = (int)(pcm.size() / 2);
                while (pos < total) {
                    av_frame_make_writable(af);
                    const int n = std::min<int64_t>(fs, total - pos);
                    if (aenc->sample_fmt == AV_SAMPLE_FMT_S16) {
                        int16_t *dst = (int16_t *)af->data[0];
                        for (int i = 0; i < fs; ++i) {
                            if (i < n) {
                                float lv = pcm[(size_t)(pos + i) * 2] * pcmGain;
                                float rv = pcm[(size_t)(pos + i) * 2 + 1] * pcmGain;
                                lv = lv > 1.0f ? 1.0f : (lv < -1.0f ? -1.0f : lv);
                                rv = rv > 1.0f ? 1.0f : (rv < -1.0f ? -1.0f : rv);
                                dst[i * 2] = (int16_t)(lv * 32767.0f);
                                dst[i * 2 + 1] = (int16_t)(rv * 32767.0f);
                            } else {
                                dst[i * 2] = 0;
                                dst[i * 2 + 1] = 0;
                            }
                        }
                    } else {
                        float *l = (float *)af->extended_data[0];
                        float *r = (float *)af->extended_data[1];
                        for (int i = 0; i < n; ++i) {
                            float lv = pcm[(size_t)(pos + i) * 2] * pcmGain;
                            float rv = pcm[(size_t)(pos + i) * 2 + 1] * pcmGain;
                            l[i] = lv > 1.0f ? 1.0f : (lv < -1.0f ? -1.0f : lv);
                            r[i] = rv > 1.0f ? 1.0f : (rv < -1.0f ? -1.0f : rv);
                        }
                        if (n < fs)
                            for (int ch = 0; ch < 2; ++ch)
                                memset(af->extended_data[ch] + n, 0, (fs - n) * sizeof(float));
                    }
                    af->pts = pos;
                    af->nb_samples = fs;
                    if (avcodec_send_frame(aenc, af) == 0) {
                        while (avcodec_receive_packet(aenc, pkt) == 0) {
                            OutPkt op;
                            op.pkt = av_packet_clone(pkt);
                            op.stream = 1;
                            op.when = pkt->pts * av_q2d(aenc->time_base);
                            op.tb = aenc->time_base;
                            packets.push_back(op);
                            apackets++;
                            av_packet_unref(pkt);
                        }
                    }
                    pos += fs;
                }
                av_frame_free(&af);
                av_packet_free(&pkt);
            }
        }

        // ---- video ----
        if (!failed && vidx >= 0) {
            OH_LOG_INFO(LOG_APP, "[vtrans] stage=3 video decode/encode");
            if (networkInput) {
                // find_stream_info 可能把网络流读到尾部；重新 open 后直接顺序读，不再探测。
                avformat_close_input(&in);
                AVDictionary *netOpts = nullptr;
                av_dict_set(&netOpts, "timeout", "5000000", 0);
                av_dict_set(&netOpts, "rw_timeout", "5000000", 0);
                if (avformat_open_input(&in, srcPath.c_str(), nullptr, &netOpts) < 0) {
                    av_dict_free(&netOpts);
                    failed = 1;
                } else {
                    av_dict_free(&netOpts);
                    vidx = av_find_best_stream(in, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
                }
            } else if (av_seek_frame(in, -1, 0, AVSEEK_FLAG_BACKWARD) < 0) {
                OH_LOG_WARN(LOG_APP, "[vtrans] seek back failed");
            }            if (!failed && !networkInput) avformat_flush(in);
            AVCodecParameters *par = in->streams[vidx]->codecpar;
            const int inW = par->width & ~1;
            const int inH = par->height & ~1;
            int outW = inW, outH = inH;
            if (resolution == "720p") { outW = 1280; outH = 720; }
            else if (resolution == "1080p") { outW = 1920; outH = 1080; }
            OH_LOG_INFO(LOG_APP, "[vtrans] output %{public}dx%{public}d res=%{public}s",
                        outW, outH, resolution.c_str());
            const AVCodec *d = avcodec_find_decoder(par->codec_id);
            vdec = avcodec_alloc_context3(d);
            if (!d || !vdec || avcodec_parameters_to_context(vdec, par) < 0 ||
                avcodec_open2(vdec, d, nullptr) < 0) failed = 3;
            const AVCodec *e = avcodec_find_encoder_by_name(hevc ? "hevc_ohcodec" : "h264_ohcodec");
            if (!failed && !e) failed = 4;
            AVRational srcRate = in->streams[vidx]->avg_frame_rate;
            if (srcRate.num <= 0 || srcRate.den <= 0) srcRate = AVRational{24, 1};
            AVRational encRate = srcRate;
            if (plan.speed != 1.0) {
                encRate.num = (int)(srcRate.num * plan.speed + 0.5);
                if (encRate.num < 1) encRate.num = 1;
            }
            if (!failed) {
                venc = avcodec_alloc_context3(e);
                venc->width = outW;
                venc->height = outH;
                venc->time_base = AVRational{srcRate.den, srcRate.num};
                venc->framerate = srcRate;
                venc->pix_fmt = AV_PIX_FMT_NV12;
                venc->bit_rate = (outW >= 1920) ? 8000000 : 4000000;
                venc->gop_size = 48;
                venc->max_b_frames = 0;
                if (container == "avi") venc->flags &= ~AV_CODEC_FLAG_GLOBAL_HEADER;
                AVDictionary *opts = nullptr;
                av_dict_set(&opts, "allow_sw", "1", 0);
                int er = avcodec_open2(venc, e, &opts);
                av_dict_free(&opts);
                if (er < 0) failed = 5;
            }
            if (!failed) {
                frame = av_frame_alloc();
                nv = av_frame_alloc();
                nv->format = AV_PIX_FMT_NV12;
                nv->width = (watermark || !imagePath.empty()) ? inW : outW;
                nv->height = (watermark || !imagePath.empty()) ? inH : outH;
                if (av_frame_get_buffer(nv, 32) < 0) failed = 6;
            }
            if (!failed) {
                pkt = av_packet_alloc();
                const AVRational outTb = AVRational{srcRate.den, srcRate.num};
                const int64_t trimStartPts = plan.trim ? (int64_t)(plan.trimStart * srcRate.num / srcRate.den) : 0;
                const int64_t trimEndPts = (plan.trim && plan.trimEnd >= 0.0)
                    ? (int64_t)(plan.trimEnd * srcRate.num / srcRate.den) : INT64_MAX;
                if (!HasJsonKey(optionsJson, "textX") && !HasJsonKey(optionsJson, "x")) {
                    if (wmPosition == "top-right") { plan.textX = "w-tw-24"; plan.textY = "24"; }
                    else if (wmPosition == "bottom-left") { plan.textX = "24"; plan.textY = "h-th-24"; }
                    else if (wmPosition == "bottom-right") { plan.textX = "w-tw-24"; plan.textY = "h-th-24"; }
                    else if (wmPosition == "center") { plan.textX = "(w-tw)/2"; plan.textY = "(h-th)/2"; }
                    else { plan.textX = "24"; plan.textY = "24"; }
                }
                TempSubtitleFile tempSubtitle;
                VideoPlan effectivePlan = plan;
                if (!effectivePlan.subtitlePath.empty() &&
                    effectivePlan.subtitleTimebase == SubtitleTimebase::Source) {
                    std::string lower = effectivePlan.subtitlePath;
                    std::transform(lower.begin(), lower.end(), lower.begin(),
                                   [](unsigned char c) { return (char)std::tolower(c); });
                    const bool vtt = lower.size() >= 4 && lower.substr(lower.size() - 4) == ".vtt";
                    if (vtt) {
                        OH_LOG_WARN(LOG_APP, "[subs] source timebase unsupported for .vtt; skip subtitles");
                        effectivePlan.subtitlePath.clear();
                    } else if (plan.trim || plan.speed != 1.0) {
                        std::string err, fmt;
                        int dropped = 0;
                        if (RewriteSubtitleToOutputTime(plan.subtitlePath, plan.subtitleTempDir,
                                                       plan.trimStart, plan.trimEnd, plan.speed,
                                                       &tempSubtitle, &err, &dropped, &fmt)) {
                            effectivePlan.subtitlePath = tempSubtitle.Path();
                            OH_LOG_INFO(LOG_APP,
                                        "[subs] timebase=source format=%{public}s temp=%{public}s dropped=%{public}d",
                                        fmt.c_str(), effectivePlan.subtitlePath.c_str(), dropped);
                        } else {
                            OH_LOG_ERROR(LOG_APP,
                                         "[subs] timebase=source parse failed file=%{public}s reason=%{public}s; skip subtitles",
                                         plan.subtitlePath.c_str(), err.c_str());
                            effectivePlan.subtitlePath.clear();
                        }
                    }
                }
                ImageOverlayFilter img;
                PipVideo pip;
                bool pipOk = false;
                if (!plan.pipPath.empty()) {
                    pipOk = pip.Open(plan.pipPath);
                    OH_LOG_INFO(LOG_APP, "[vtrans] pip open=%{public}d path=%{public}s size=%{public}dx%{public}d",
                                pipOk ? 1 : 0, plan.pipPath.c_str(), pip.Width(), pip.Height());
                }
                AVFrame *logoFrame = nullptr;
                if (!pipOk && !imagePath.empty()) {
                    std::string imgErr;
                    logoFrame = LoadImageToFrame(imagePath, &imgErr);
                    if (logoFrame && plan.rotate != 0) {
                        AVFrame *rot = RotateLogo(logoFrame, plan.rotate);
                        if (rot) { av_frame_free(&logoFrame); logoFrame = rot; }
                    }
                    if (!logoFrame) OH_LOG_ERROR(LOG_APP, "[overlay] image load failed: %{public}s", imgErr.c_str());
                }
                const bool useGraph = watermark || logoFrame != nullptr || pipOk ||
                                      !effectivePlan.subtitlePath.empty();
                bool wmOk = false;
                if (useGraph) {
                    wmOk = img.Init(inW, inH, outW, outH,
                                    pipOk ? pip.Width() : (logoFrame ? logoFrame->width : 0),
                                    pipOk ? pip.Height() : (logoFrame ? logoFrame->height : 0),
                                    fontPath, wmText, AVRational{1, 1000}, effectivePlan);
                    if (wmOk && logoFrame && !pipOk) wmOk = img.SendLogo(logoFrame) >= 0;
                }
                if (logoFrame) av_frame_free(&logoFrame);
                OH_LOG_INFO(LOG_APP, "[vtrans] image=%{public}d text=%{public}d usePlan=%{public}d rotate=%{public}d",
                            imagePath.empty() ? 0 : 1, watermark ? 1 : 0, wmOk ? 1 : 0, plan.rotate);
                if (useGraph && !wmOk) {
                    failed = 20;
                    SetStatus(3, "{\"state\":3,\"code\":\"E_FILTER_INIT_FAILED\"}");
                }
                double speedAcc = 0.0;
                int64_t sendPts = 0;
                auto enqueueVideoPacket = [&]() {
                    OutPkt op;
                    op.pkt = av_packet_clone(pkt);
                    op.stream = 0;
                    const bool bad_ts = (pkt->dts == AV_NOPTS_VALUE || pkt->pts == 0);
                    int64_t stamp = bad_ts ? vpackets : (pkt->dts != AV_NOPTS_VALUE ? pkt->dts : pkt->pts);
                    if (bad_ts) {
                        op.pkt->pts = stamp;
                        op.pkt->dts = stamp;
                    }
                    op.when = stamp * av_q2d(outTb);
                    op.tb = outTb;
                    packets.push_back(op);
                    encodedFrames++;
                    vpackets++;
                    av_packet_unref(pkt);
                };
                while (!failed) {
                    int rr = av_read_frame(in, pkt);
                    if (rr == AVERROR(EAGAIN)) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(5));
                        continue;
                    }
                    if (rr < 0) break;
                    if (pkt->stream_index != vidx) { av_packet_unref(pkt); continue; }
                    if (avcodec_send_packet(vdec, pkt) == 0) {
                        while (avcodec_receive_frame(vdec, frame) == 0) {
                            decodedFrames++;
                            av_frame_make_writable(nv);
                            ScaleToNv12(frame, nv);
                            nv->pts = frames++;
                            if (plan.trim) {
                                if (nv->pts < trimStartPts || nv->pts >= trimEndPts) {
                                    trimmedFrames++;
                                    continue;
                                }
                                nv->pts -= trimStartPts;
                            }
                            nv->pts = (int64_t)(nv->pts * 1000.0 * srcRate.den / srcRate.num + 0.5);
                            if (plan.speed > 0.0) nv->pts = (int64_t)(nv->pts / plan.speed + 0.5);
                            AVFrame *filtered = nullptr;
                            AVFrame *sendFrame = nv;
                            if (wmOk) {
                                if (pipOk) {
                                    AVFrame *pf = nullptr;
                                    if (pip.Next(&pf) > 0) {
                                        pf->pts = nv->pts;
                                        img.SendLogo(pf);
                                    }
                                }
                                filtered = av_frame_alloc();
                                int fr = filtered ? img.Run(nv, filtered) : -1;
                                if (fr == 0) {
                                    if (filtered->pts == AV_NOPTS_VALUE) filtered->pts = nv->pts;
                                    sendFrame = filtered;
                                } else if (fr == AVERROR(EAGAIN) || fr == AVERROR_EOF) {
                                    if (filtered) av_frame_free(&filtered);
                                    continue;
                                } else {
                                    if (filtered) av_frame_free(&filtered);
                                    filtered = nullptr;
                                }
                            }
                            if (sendFrame) sendFrame->pts = sendPts;
                            sendPts++;
                            filteredFrames++;
                            int sfr;
                            for (;;) {
                                sfr = avcodec_send_frame(venc, sendFrame);
                                if (sfr != AVERROR(EAGAIN)) break;
                                while (avcodec_receive_packet(venc, pkt) == 0) {
                                    enqueueVideoPacket();
                                }
                            }
                            if (sfr < 0) {
                                char eb[128] = {0}; av_strerror(sfr, eb, sizeof(eb));
                                OH_LOG_ERROR(LOG_APP, "[plan] send_frame rc=%{public}d err=%{public}s pts=%{public}lld",
                                             sfr, eb, (long long)sendFrame->pts);
                                failed = 21;
                            }
                            if (sfr == 0) {
                                while (avcodec_receive_packet(venc, pkt) == 0) {
                                    enqueueVideoPacket();
                                }
                            }
                            if (filtered) av_frame_free(&filtered);
                        }
                    }
                    av_packet_unref(pkt);
                }
                if (wmOk) {
                    int eosRet = img.SendEOS();
                    OH_LOG_INFO(LOG_APP, "[wm] EOS sent ret=%{public}d", eosRet);
                    int drained = 0;
                    while (true) {
                        AVFrame *of = av_frame_alloc();
                        int r = img.Receive(of);
                        if (r < 0) {
                            OH_LOG_INFO(LOG_APP, "[wm] drain end r=%{public}d frames=%{public}d", r, drained);
                            av_frame_free(&of);
                            break;
                        }
                        of->pts = frames++;
                        if (avcodec_send_frame(venc, of) == 0) {
                            while (avcodec_receive_packet(venc, pkt) == 0) {
                                OutPkt op;
                                op.pkt = av_packet_clone(pkt);
                                op.stream = 0;
                                const bool bad_ts = (pkt->dts == AV_NOPTS_VALUE || pkt->pts == 0);
                                int64_t stamp = bad_ts ? vpackets : (pkt->dts != AV_NOPTS_VALUE ? pkt->dts : pkt->pts);
                                if (bad_ts) {
                                    op.pkt->pts = stamp;
                                    op.pkt->dts = stamp;
                                }
                                op.when = stamp * av_q2d(outTb);
                                op.tb = outTb;
                                packets.push_back(op);
                                vpackets++;
                                av_packet_unref(pkt);
                            }
                        }
                        av_frame_free(&of);
                        drained++;
                    }
                }
                avcodec_send_frame(venc, nullptr);
                while (avcodec_receive_packet(venc, pkt) == 0) {
                    OutPkt op;
                    op.pkt = av_packet_clone(pkt);
                    op.stream = 0;
                    const bool bad_ts = (pkt->dts == AV_NOPTS_VALUE || pkt->pts == 0);
                    int64_t stamp = bad_ts ? vpackets : (pkt->dts != AV_NOPTS_VALUE ? pkt->dts : pkt->pts);
                    if (bad_ts) {
                        op.pkt->pts = stamp;
                        op.pkt->dts = stamp;
                    }
                    op.when = stamp * av_q2d(outTb);
                    op.tb = outTb;
                    packets.push_back(op);
                    encodedFrames++;
                    vpackets++;
                    av_packet_unref(pkt);
                }
                OH_LOG_INFO(LOG_APP, "[vtrans] stage=6 video frames=%{public}d packets=%{public}d filtered_frames=%{public}lld encoded_frames=%{public}lld",
                            frames, vpackets, (long long)filteredFrames, (long long)encodedFrames);
            }
        }

        // 手写 AVCC 极易在海思芯片上引发随机花屏，故采用 TS 中转 + FFmpeg 原生 remux。
        // ---- two-stage mux: AnnexB -> MPEG-TS -> MP4 remux ----
        if (!failed) {
            if (MuxTsThenMp4(packets, venc, aenc, dstPath, container, plan.speed, &muxedFrames) != 0) failed = 11;
        }
        OH_LOG_INFO(LOG_APP, "[vtrans] frame_stats decoded=%{public}lld trimmed=%{public}lld filtered=%{public}lld encoded=%{public}lld muxed=%{public}lld",
                    (long long)decodedFrames, (long long)trimmedFrames,
                    (long long)filteredFrames, (long long)encodedFrames,
                    (long long)muxedFrames);
        if (decodedFrames != trimmedFrames + filteredFrames) {
            OH_LOG_WARN(LOG_APP, "[vtrans] frame mismatch decoded=%{public}lld != trimmed=%{public}lld + filtered=%{public}lld diff=%{public}lld",
                        (long long)decodedFrames, (long long)trimmedFrames,
                        (long long)filteredFrames,
                        (long long)(decodedFrames - trimmedFrames - filteredFrames));
        }
        if (filteredFrames != encodedFrames) {
            OH_LOG_WARN(LOG_APP, "[vtrans] frame mismatch filtered=%{public}lld != encoded=%{public}lld diff=%{public}lld",
                        (long long)filteredFrames, (long long)encodedFrames,
                        (long long)(filteredFrames - encodedFrames));
        }
        if (encodedFrames != muxedFrames) {
            OH_LOG_WARN(LOG_APP, "[vtrans] frame mismatch encoded=%{public}lld != muxed=%{public}lld diff=%{public}lld",
                        (long long)encodedFrames, (long long)muxedFrames,
                        (long long)(encodedFrames - muxedFrames));
        }
        if (out) {
            if (out->pb) avio_closep(&out->pb);
            avformat_free_context(out);
            out = nullptr;
        }
        struct stat st{};
        if (!failed && (stat(dstPath.c_str(), &st) != 0 || st.st_size <= 0)) failed = 13;
        if (!failed) {
            std::ostringstream os;
            os << "{\"state\":2,\"size\":" << (long long)st.st_size
               << ",\"frames\":" << frames << ",\"vpackets\":" << vpackets
               << ",\"apackets\":" << apackets
               << ",\"decoded_frames\":" << (long long)decodedFrames
               << ",\"trimmed_frames\":" << (long long)trimmedFrames
               << ",\"filtered_frames\":" << (long long)filteredFrames
               << ",\"encoded_frames\":" << (long long)encodedFrames
               << ",\"muxed_frames\":" << (long long)muxedFrames << "}";
            SetStatus(2, os.str());
            if (result) *result = os.str();
            OH_LOG_INFO(LOG_APP, "[vtrans] stage=12 done size=%{public}lld",
                        (long long)st.st_size);
        }
    } catch (...) {
        failed = 99;
        OH_LOG_ERROR(LOG_APP, "[vtrans] stage=99 exception");
    }

    if (frame) av_frame_free(&frame);
    if (nv) av_frame_free(&nv);
    if (pkt) av_packet_free(&pkt);
    if (swr) swr_free(&swr);
    if (vdec) avcodec_free_context(&vdec);
    if (venc) avcodec_free_context(&venc);
    if (adec) avcodec_free_context(&adec);
    if (aenc) avcodec_free_context(&aenc);
    if (in) avformat_close_input(&in);
    for (auto &p : packets) av_packet_free(&p.pkt);

    if (failed) {
        std::ostringstream os;
        if (failed == 5) {
            os << "{\"state\":3,\"stage\":5,\"error\":\"no_available_video_encoder\","
                  "\"message\":\"no usable H.264/H.265 encoder on this device\"}";
        } else {
            os << "{\"state\":3,\"stage\":" << failed << "}";
        }
        SetStatus(3, os.str());
        if (result) *result = os.str();
        OH_LOG_ERROR(LOG_APP, "[vtrans] failed=%{public}d", failed);
        return -1;
    }
    return 0;
}
