#include "network_avio.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include <hilog/log.h>
extern "C" {
#include <libavformat/avformat.h>
}

#define NAVIO_LOG(...) OH_LOG_INFO(LOG_APP, "[avio] " __VA_ARGS__)

namespace network_avio {
namespace {

constexpr size_t kRingCapacity = 4 * 1024 * 1024;
constexpr int kReadBuffer = 64 * 1024;

class RingBuffer {
public:
    explicit RingBuffer(size_t capacity) : buf_(capacity) {}

    bool Append(const uint8_t *data, size_t size, bool *wasFull) {
        if (size == 0) { SetEof(); return true; }
        size_t off = 0;
        std::unique_lock<std::mutex> lock(mu_);
        while (off < size) {
            if (stop_) return false;
            notFull_.wait_for(lock, std::chrono::milliseconds(200), [&] {
                return stop_ || size_ < buf_.size();
            });
            if (stop_) return false;
            if (size_ == buf_.size()) { if (wasFull) *wasFull = true; continue; }
            const size_t space = buf_.size() - size_;
            const size_t n = std::min(space, size - off);
            const size_t tail = (head_ + size_) % buf_.size();
            const size_t first = std::min(n, buf_.size() - tail);
            std::memcpy(buf_.data() + tail, data + off, first);
            if (n > first) std::memcpy(buf_.data(), data + off + first, n - first);
            size_ += n;
            off += n;
            notEmpty_.notify_all();
        }
        return true;
    }

    void SetEof() {
        std::lock_guard<std::mutex> lock(mu_);
        eof_ = true;
        notEmpty_.notify_all();
    }

    void Stop() {
        std::lock_guard<std::mutex> lock(mu_);
        stop_ = true;
        notEmpty_.notify_all();
        notFull_.notify_all();
    }

    int Read(uint8_t *dst, int size) {
        std::unique_lock<std::mutex> lock(mu_);
        while (size_ == 0 && !eof_ && !stop_) {
            notEmpty_.wait_for(lock, std::chrono::milliseconds(200));
        }
        if (stop_) return AVERROR_EXIT;
        if (size_ == 0) return AVERROR_EOF;
        const size_t n = std::min((size_t)size, size_);
        const size_t first = std::min(n, buf_.size() - head_);
        std::memcpy(dst, buf_.data() + head_, first);
        if (n > first) std::memcpy(dst + first, buf_.data(), n - first);
        head_ = (head_ + n) % buf_.size();
        size_ -= n;
        notFull_.notify_all();
        return (int)n;
    }

private:
    std::mutex mu_;
    std::condition_variable notEmpty_, notFull_;
    std::vector<uint8_t> buf_;
    size_t head_ = 0, size_ = 0;
    bool eof_ = false, stop_ = false;
};

struct Session {
    std::mutex mu;
    std::shared_ptr<RingBuffer> ring = std::make_shared<RingBuffer>(kRingCapacity);
    std::thread thread;
    std::atomic<bool> done{false};
    std::string status = "idle";
    std::string detail;
    std::atomic<int64_t> fedBytes{0};
};

std::mutex gMu;
std::shared_ptr<Session> gSession;

int ReadPacket(void *opaque, uint8_t *buf, int size) {
    auto *ring = static_cast<RingBuffer *>(opaque);
    return ring ? ring->Read(buf, size) : AVERROR_EXIT;
}

int64_t SeekNoop(void *, int64_t, int) {
    return AVERROR(ENOSYS);
}

void OpenThread(std::shared_ptr<Session> s, std::string dst) {
    auto setStatus = [&](const std::string &state, const std::string &detail) {
        std::lock_guard<std::mutex> lock(s->mu);
        s->status = state;
        s->detail = detail;
        s->done = true;
        NAVIO_LOG("state=%{public}s detail=%{public}s", state.c_str(), detail.c_str());
    };
    uint8_t *iobuf = (uint8_t *)av_malloc(kReadBuffer);
    AVIOContext *avio = avio_alloc_context(iobuf, kReadBuffer, 0, s->ring.get(),
                                           ReadPacket, nullptr, SeekNoop);
    if (!avio) {
        av_free(iobuf);
        setStatus("failed", "avio_alloc_context");
        return;
    }
    avio->seekable = 0;
    AVFormatContext *fmt = avformat_alloc_context();
    if (!fmt) {
        avio_context_free(&avio);
        setStatus("failed", "avformat_alloc_context");
        return;
    }
    fmt->pb = avio;
    fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
    const AVInputFormat *hint = av_find_input_format("mp4");
    AVDictionary *openOpts = nullptr;
    av_dict_set(&openOpts, "protocol_whitelist", "file", 0);
    const int openRet = avformat_open_input(&fmt, "custom-network-input", hint, &openOpts);
    av_dict_free(&openOpts);
    char oerr[AV_ERROR_MAX_STRING_SIZE] = {0};
    av_strerror(openRet, oerr, sizeof(oerr));
    OH_LOG_INFO(LOG_APP, "[avio] open ret=%{public}d %{public}s streams=%{public}d", openRet, oerr, fmt ? (int)fmt->nb_streams : -1);
    if (openRet < 0) {
        char e[AV_ERROR_MAX_STRING_SIZE] = {0};
        av_strerror(openRet, e, sizeof(e));
        if (fmt->pb == avio) fmt->pb = nullptr;
        avformat_close_input(&fmt);
        avio_context_free(&avio);
        setStatus("failed", std::string("open: ") + e);
        return;
    }
    const int infoRet = dst.empty() ? avformat_find_stream_info(fmt, nullptr) : 0;
    if (infoRet < 0) {
        char e[AV_ERROR_MAX_STRING_SIZE] = {0};
        av_strerror(infoRet, e, sizeof(e));
        fmt->pb = nullptr;
        avformat_close_input(&fmt);
        avio_context_free(&avio);
        setStatus("failed", std::string("stream_info: ") + e);
        return;
    }
    std::string detail = "streams=" + std::to_string(fmt->nb_streams);
    int v = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (v >= 0) {
        detail += " video=" + std::to_string(fmt->streams[v]->codecpar->width) + "x" +
                  std::to_string(fmt->streams[v]->codecpar->height);
    }
    AVFormatContext *out = nullptr;
    AVPacket *pkt = nullptr;
    if (!dst.empty()) {
        if (avformat_alloc_output_context2(&out, nullptr, "mp4", dst.c_str()) < 0) {
            setStatus("failed", "alloc output");
            fmt->pb = nullptr;
            avformat_close_input(&fmt);
            avio_context_free(&avio);
            return;
        }
        int map[64];
        for (int i = 0; i < 64; ++i) map[i] = -1;
        for (unsigned i = 0; i < fmt->nb_streams && i < 64; ++i) {
            AVStream *src = fmt->streams[i];
            if (src->codecpar->codec_type != AVMEDIA_TYPE_VIDEO &&
                src->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) continue;
            AVStream *dstStream = avformat_new_stream(out, nullptr);
            if (!dstStream || avcodec_parameters_copy(dstStream->codecpar, src->codecpar) < 0) {
                setStatus("failed", "copy output stream");
                avformat_free_context(out);
                fmt->pb = nullptr;
                avformat_close_input(&fmt);
                avio_context_free(&avio);
                return;
            }
            dstStream->codecpar->codec_tag = 0;
            dstStream->time_base = src->time_base;
            map[i] = dstStream->index;
        }
        if (avio_open(&out->pb, dst.c_str(), AVIO_FLAG_WRITE) < 0 ||
            avformat_write_header(out, nullptr) < 0) {
            setStatus("failed", "write output header");
            if (out->pb) avio_closep(&out->pb);
            avformat_free_context(out);
            fmt->pb = nullptr;
            avformat_close_input(&fmt);
            avio_context_free(&avio);
            return;
        }
        pkt = av_packet_alloc();
        int packets = 0;
        while (av_read_frame(fmt, pkt) >= 0) {
            if (pkt->stream_index >= 0 && pkt->stream_index < 64 &&
                map[pkt->stream_index] >= 0) {
                AVStream *src = fmt->streams[pkt->stream_index];
                AVStream *dstStream = out->streams[map[pkt->stream_index]];
                av_packet_rescale_ts(pkt, src->time_base, dstStream->time_base);
                pkt->stream_index = dstStream->index;
                pkt->pos = -1;
                if (av_interleaved_write_frame(out, pkt) < 0) {
                    setStatus("failed", "write packet");
                    av_packet_free(&pkt);
                    av_write_trailer(out);
                    avio_closep(&out->pb);
                    avformat_free_context(out);
                    fmt->pb = nullptr;
                    avformat_close_input(&fmt);
                    avio_context_free(&avio);
                    return;
                }
                packets++;
            }
            av_packet_unref(pkt);
        }
        av_packet_free(&pkt);
        av_write_trailer(out);
        avio_closep(&out->pb);
        avformat_free_context(out);
        detail += " remux_packets=" + std::to_string(packets);
    }
    fmt->pb = nullptr;
    avformat_close_input(&fmt);
    avio_context_free(&avio);
    OH_LOG_INFO(LOG_APP, "[avio] completed %{public}s", detail.c_str());
    setStatus("completed", detail);
}

}  // namespace

int Start(const std::string &dummyUrl, const std::string &dstPath) {
    Stop();
    auto s = std::make_shared<Session>();
    {
        std::lock_guard<std::mutex> lock(gMu);
        gSession = s;
        s->status = "opening";
        s->detail = dummyUrl.empty() ? "custom-network-input" : dummyUrl;
    }
    s->thread = std::thread(OpenThread, s, dstPath);
    NAVIO_LOG("start ring=%{public}d dst=%{public}s", (int)kRingCapacity, dstPath.c_str());
    return 0;
}

int Feed(const uint8_t *data, size_t size, size_t *accepted, bool *full) {
    std::shared_ptr<Session> s;
    {
        std::lock_guard<std::mutex> lock(gMu);
        s = gSession;
    }
    if (!s) return -1;
    bool wasFull = false;
    if (!s->ring->Append(data, size, &wasFull)) return -2;
    s->fedBytes.fetch_add((int64_t)size);
    if (accepted) *accepted = size;
    if (full) *full = wasFull;
    return 0;
}

int Stop() {
    std::shared_ptr<Session> s;
    {
        std::lock_guard<std::mutex> lock(gMu);
        s = gSession;
        gSession.reset();
    }
    if (!s) return 0;
    s->ring->Stop();
    if (s->thread.joinable()) s->thread.join();
    NAVIO_LOG("stopped fed=%{public}lld", (long long)s->fedBytes.load());
    return 0;
}

std::string StatusJson() {
    std::shared_ptr<Session> s;
    {
        std::lock_guard<std::mutex> lock(gMu);
        s = gSession;
    }
    if (!s) return "{\"state\":\"idle\"}";
    std::lock_guard<std::mutex> lock(s->mu);
    std::string state = s->status;
    std::string detail = s->detail;
    auto esc = [](const std::string &in) {
        std::string out;
        for (char c : in) {
            if (c == '"' || c == '\\') out += '\\';
            if (c == '\n' || c == '\r') out += ' ';
            else out += c;
        }
        return out;
    };
    return "{\"state\":\"" + esc(state) + "\",\"detail\":\"" + esc(detail) +
           "\",\"fed\":" + std::to_string(s->fedBytes.load()) + "}";
}

}  // namespace network_avio
