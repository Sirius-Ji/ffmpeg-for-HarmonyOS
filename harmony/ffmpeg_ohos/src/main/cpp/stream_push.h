#ifndef STREAM_PUSH_H
#define STREAM_PUSH_H

#include <string>

int PushStream(const std::string &srcPath, const std::string &rtmpUrl, std::string *result);
int StartPush(const std::string &srcPath, const std::string &rtmpUrl, std::string *result);
int StopPush();
std::string PushStatusJson();
int PipeProbe(const std::string &srcPath, std::string *result);
int FifoProbe(const std::string &fifoPath, const std::string &srcPath, std::string *result);

#endif
