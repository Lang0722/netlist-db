#pragma once

#include <chrono>

// What a test gives a run that took far too long before a fix. A build with
// sanitizers (`-DSPICE_SANITIZE=...`) is several times slower, and gets more.
constexpr std::chrono::seconds time_limit(int seconds) {
#ifdef SPICE_SANITIZED
    return std::chrono::seconds(10 * seconds);
#else
    return std::chrono::seconds(seconds);
#endif
}
