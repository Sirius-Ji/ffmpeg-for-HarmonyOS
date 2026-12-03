#include "stream_push.h"
#include "input_policy.h"

#include <cstdio>
#include <atomic>
#include <chrono>
#include <mutex>
#include <fstream>
#include <thread>
#include <vector>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <hilog/log.h>
extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/error.h>
}
#define PUSH_LOG(...) OH_LOG_INFO(LOG_APP, "[push] " __VA_ARGS__)

static std::atomic<bool> gStopPush{false};
static std::atomic<int64_t> gPushBytes{0};
static std::atomic<int64_t> gPushStartMs{0};
static std::atomic<int> gPushState{0};
static std::mutex gPushMu;
static std::string gPushError;
static std::thread gPushThread;
static int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

int PushStream(const std::string &srcPath, const std::string &rtmpUrl, std::string *result) {
    gPushState = 1;
    gPushStartMs = NowMs();
    gPushBytes = 0;
    { std::lock_guard<std::mutex> lock(gPushMu); gPushError.clear(); }
    AVFormatContext *in = nullptr, *out = nullptr;
    AVPacket *pkt = nullptr;
    AVDictionary *outOpts = nullptr;
    int ret = -1;
    AVDictionary *inOpts = nullptr;
    av_dict_set(&inOpts, "protocol_whitelist", "file", 0);
    if (OpenInputWithPolicy(&in, srcPath, InputPolicy::PushSource, &inOpts) < 0 ||
        avformat_find_stream_info(in, nullptr) < 0) {
        av_dict_free(&inOpts);
        if (result) *result = "{\"error\":\"open source failed\"}";
        PUSH_LOG("open source failed: %s", srcPath.c_str());
        return -1;
    }
    av_dict_free(&inOpts);
    if (avformat_alloc_output_context2(&out, nullptr, "flv", rtmpUrl.c_str()) < 0) {
        avformat_close_input(&in);
        if (result) *result = "{\"error\":\"alloc flv output failed\"}";
        return -2;
    }
    int map[64];
    for (int i = 0; i < 64; ++i) map[i] = -1;
    for (unsigned i = 0; i < in->nb_streams && i < 64; ++i) {
        AVStream *src = in->streams[i];
        if (src->codecpar->codec_type != AVMEDIA_TYPE_VIDEO &&
            src->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) continue;
        AVStream *dst = avformat_new_stream(out, nullptr);
        if (!dst || avcodec_parameters_copy(dst->codecpar, src->codecpar) < 0) {
            if (result) *result = "{\"error\":\"copy stream failed\"}";
            goto fail;
        }
        dst->codecpar->codec_tag = 0;
        dst->time_base = src->time_base;
        map[i] = dst->index;
    }
    av_dict_set(&outOpts, "protocol_whitelist", "rtmp", 0);
    if (avio_open2(&out->pb, rtmpUrl.c_str(), AVIO_FLAG_WRITE, nullptr, &outOpts) < 0 ||
        avformat_write_header(out, nullptr) < 0) {
        av_dict_free(&outOpts);
        if (result) *result = "{\"error\":\"open rtmp failed\"}";
        PUSH_LOG("open rtmp failed: %s", rtmpUrl.c_str());
        goto fail;
    }
    av_dict_free(&outOpts);
    pkt = av_packet_alloc();
    if (!pkt) { if (result) *result = "{\"error\":\"packet alloc failed\"}"; goto fail; }
    {
        int packets = 0;
        while (av_read_frame(in, pkt) >= 0) {
            if (gStopPush.load()) break;
            if (pkt->stream_index >= 0 && pkt->stream_index < 64 && map[pkt->stream_index] >= 0) {
                AVStream *src = in->streams[pkt->stream_index];
                AVStream *dst = out->streams[map[pkt->stream_index]];
                av_packet_rescale_ts(pkt, src->time_base, dst->time_base);
                pkt->stream_index = dst->index;
                pkt->pos = -1;
                if (av_interleaved_write_frame(out, pkt) < 0) {
                    av_packet_unref(pkt);
                    if (result) *result = "{\"error\":\"rtmp write failed\"}";
                    goto fail;
                }
                packets++;
                gPushBytes.fetch_add(pkt->size);
            }
            av_packet_unref(pkt);
        }
        av_write_trailer(out);
        if (result) *result = "{\"state\":\"done\",\"packets\":" + std::to_string(packets) + "}";
        PUSH_LOG("rtmp done packets=%d url=%s", packets, rtmpUrl.c_str());
        ret = 0;
    }
fail:
    if (pkt) av_packet_free(&pkt);
    if (out) { if (out->pb) avio_closep(&out->pb); avformat_free_context(out); }
    if (in) avformat_close_input(&in);
    gPushState = gStopPush.load() ? 4 : (ret == 0 ? 2 : 3);
    if (ret != 0 && !gStopPush.load()) {
        std::lock_guard<std::mutex> lock(gPushMu);
        if (gPushError.empty()) gPushError = "push failed";
    }
    return ret;
}

int StartPush(const std::string &srcPath, const std::string &rtmpUrl, std::string *result) {
    StopPush();
    gStopPush = false;
    gPushState = 1;
    gPushBytes = 0;
    gPushStartMs = NowMs();
    { std::lock_guard<std::mutex> lock(gPushMu); gPushError.clear(); }
    gPushThread = std::thread([srcPath, rtmpUrl]() {
        std::string ignored;
        PushStream(srcPath, rtmpUrl, &ignored);
    });
    if (result) *result = "{\"state\":\"started\"}";
    return 0;
}

int StopPush() {
    gStopPush = true;
    if (gPushThread.joinable()) gPushThread.join();
    gPushState = 4;
    return 0;
}

std::string PushStatusJson() {
    int state = gPushState.load();
    const char *name = state == 1 ? "running" : state == 2 ? "done" : state == 3 ? "failed" : state == 4 ? "stopped" : "idle";
    std::string err;
    { std::lock_guard<std::mutex> lock(gPushMu); err = gPushError; }
    for (char &c : err) { if (c == '"' || c == '\\') c = ' '; if (c == '\n' || c == '\r') c = ' '; }
    int64_t elapsed = gPushStartMs.load() > 0 ? NowMs() - gPushStartMs.load() : 0;
    return std::string("{\"state\":\"") + name + "\",\"bytesSent\":" + std::to_string(gPushBytes.load()) +
           ",\"durationMs\":" + std::to_string(elapsed) + ",\"error\":\"" + err + "\"}";
}

int FifoProbe(const std::string &fifoPath, const std::string &srcPath, std::string *result) {
    unlink(fifoPath.c_str());
    if (mkfifo(fifoPath.c_str(), 0600) != 0) {
        if (result) *result = "{\"error\":\"mkfifo failed\"}";
        PUSH_LOG("mkfifo failed path=%s", fifoPath.c_str());
        return -1;
    }
    std::thread writer([fifoPath, srcPath]() {
        int fd = open(fifoPath.c_str(), O_WRONLY);
        if (fd < 0) return;
        std::ifstream f(srcPath, std::ios::binary);
        std::vector<char> buf(64 * 1024);
        while (f) {
            f.read(buf.data(), (std::streamsize)buf.size());
            const std::streamsize n = f.gcount();
            ssize_t off = 0;
            while (off < n) {
                const ssize_t w = write(fd, buf.data() + off, (size_t)(n - off));
                if (w <= 0) break;
                off += w;
            }
        }
        close(fd);
    });
    AVFormatContext *fmt = nullptr;
    int ret = avformat_open_input(&fmt, fifoPath.c_str(), nullptr, nullptr);
    if (ret >= 0) ret = avformat_find_stream_info(fmt, nullptr);
    int streams = fmt ? (int)fmt->nb_streams : 0;
    if (fmt) avformat_close_input(&fmt);
    writer.join();
    unlink(fifoPath.c_str());
    if (ret < 0) {
        if (result) *result = "{\"error\":\"fifo open failed\"}";
        PUSH_LOG("fifo open failed ret=%d", ret);
        return -2;
    }
    if (result) *result = "{\"state\":\"done\",\"streams\":" + std::to_string(streams) + "}";
    PUSH_LOG("fifo ok streams=%d", streams);
    return 0;
}

int PipeProbe(const std::string &srcPath, std::string *result) {
    int fds[2] = {-1, -1};
    if (pipe(fds) != 0) {
        if (result) *result = "{\"error\":\"pipe failed\"}";
        return -1;
    }
    std::thread writer([fds, srcPath]() {
        std::ifstream f(srcPath, std::ios::binary);
        std::vector<char> buf(64 * 1024);
        while (f) {
            f.read(buf.data(), (std::streamsize)buf.size());
            const std::streamsize n = f.gcount();
            if (n > 0) {
                ssize_t off = 0;
                while (off < n) {
                    const ssize_t w = write(fds[1], buf.data() + off, (size_t)(n - off));
                    if (w <= 0) break;
                    off += w;
                }
            }
        }
        close(fds[1]);
    });
    char url[64];
    snprintf(url, sizeof(url), "pipe:%d", fds[0]);
    AVFormatContext *fmt = nullptr;
    int ret = avformat_open_input(&fmt, url, nullptr, nullptr);
    if (ret >= 0) ret = avformat_find_stream_info(fmt, nullptr);
    int streams = fmt ? (int)fmt->nb_streams : 0;
    if (fmt) avformat_close_input(&fmt);
    writer.join();
    if (ret < 0) {
        if (result) *result = "{\"error\":\"pipe open failed\"}";
        PUSH_LOG("pipe open failed ret=%d", ret);
        close(fds[0]);
        return -2;
    }
    if (result) *result = "{\"state\":\"done\",\"streams\":" + std::to_string(streams) + "}";
    PUSH_LOG("pipe ok streams=%d", streams);
    close(fds[0]);
    return 0;
}
