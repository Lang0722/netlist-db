// The peak resident memory of this process, in bytes.
#pragma once

#include <cstdint>

#include <sys/resource.h>

inline std::uint64_t peak_memory() {
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
    const auto peak = static_cast<std::uint64_t>(usage.ru_maxrss);
#ifdef __APPLE__
    return peak; // bytes
#else
    return peak * 1024; // KiB
#endif
}
