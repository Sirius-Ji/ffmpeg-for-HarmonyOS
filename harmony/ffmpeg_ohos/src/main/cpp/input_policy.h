#ifndef INPUT_POLICY_H
#define INPUT_POLICY_H

#include <string>

struct AVFormatContext;
struct AVDictionary;

enum class InputPolicy {
    LocalFile,    // file
    NetworkPlay,  // http,tcp
    CustomIo,     // file (custom AVIO)
    PushSource    // file
};

int OpenInputWithPolicy(AVFormatContext **fmt, const std::string &url,
                        InputPolicy policy, AVDictionary **opts);

#endif
