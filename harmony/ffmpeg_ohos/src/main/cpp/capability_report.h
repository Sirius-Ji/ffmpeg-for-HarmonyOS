#ifndef CAPABILITY_REPORT_H
#define CAPABILITY_REPORT_H

#include <string>

// Returns a JSON object like {"encoders":[{"name":"h264_ohcodec","hardware":false}]}.
// This is intentionally free of NAPI/OHOS UI dependencies so probe_test can link it.
std::string VideoCapabilityReportJson();

#endif
