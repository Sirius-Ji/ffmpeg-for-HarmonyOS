#include "input_policy.h"

extern "C" {
#include <libavformat/avformat.h>
}

int OpenInputWithPolicy(AVFormatContext **fmt, const std::string &url,
                        InputPolicy policy, AVDictionary **opts) {
    const char *whitelist = "file";
    if (policy == InputPolicy::NetworkPlay) whitelist = "http,tcp";
    if (policy == InputPolicy::CustomIo) whitelist = "file";
    if (policy == InputPolicy::PushSource) whitelist = "file";
    AVDictionary *local = nullptr;
    AVDictionary **dict = opts ? opts : &local;
    av_dict_set(dict, "protocol_whitelist", whitelist, 0);
    const int ret = avformat_open_input(fmt, url.c_str(), nullptr, dict);
    if (!opts) av_dict_free(&local);
    return ret;
}
