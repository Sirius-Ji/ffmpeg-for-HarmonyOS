#include "capability_report.h"

#include <cstdio>

int main() {
    std::printf("%s\n", VideoCapabilityReportJson().c_str());
    return 0;
}
