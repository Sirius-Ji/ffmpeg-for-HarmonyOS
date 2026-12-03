#ifndef NETWORK_AVIO_H
#define NETWORK_AVIO_H

#include <cstddef>
#include <cstdint>
#include <string>

namespace network_avio {

int Start(const std::string &dummyUrl, const std::string &dstPath);
int Feed(const uint8_t *data, size_t size, size_t *accepted, bool *full);
int Stop();
std::string StatusJson();

}  // namespace network_avio

#endif
