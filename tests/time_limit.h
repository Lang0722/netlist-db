#pragma once

#include <chrono>

using namespace std::chrono_literals; // `time_limit(500ms)`

// What a test gives a run that took far too long before a fix. A build with
// sanitizers (`-DSPICE_SANITIZE=...`) is several times slower, and gets more.
constexpr std::chrono::milliseconds time_limit(std::chrono::milliseconds limit) {
#ifdef SPICE_SANITIZED
    return 10 * limit;
#else
    return limit;
#endif
}
