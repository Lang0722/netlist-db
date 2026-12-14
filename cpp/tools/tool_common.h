// What the tools share: the diagnostics of a netlist on stderr, and a
// clock.
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <utility>
#include <vector>

#include "spice/netlist.h"

// The diagnostics of the netlist on stderr, at most 100 for each file.
inline void print_diagnostics(const spice::Netlist& netlist) {
    constexpr std::size_t kMaxPerFile = 100;
    std::vector<std::pair<const spice::SourceFile*, std::size_t>> counts;
    for (const spice::NetlistDiagnostic& d : netlist.diagnostics) {
        std::size_t* count = nullptr;
        for (auto& entry : counts) {
            if (entry.first == d.file) count = &entry.second;
        }
        if (count == nullptr) {
            counts.emplace_back(d.file, 0);
            count = &counts.back().second;
        }
        if (++*count > kMaxPerFile) continue;
        const char* label = d.diagnostic.is_warning() ? "warning" : "error";
        std::fprintf(stderr, "%s: %s:%u: %s\n", label, d.file->path.c_str(), d.diagnostic.pos.line,
                     d.diagnostic.message.c_str());
    }
    for (const auto& entry : counts) {
        if (entry.second <= kMaxPerFile) continue;
        std::fprintf(stderr, "%s: %zu more diagnostic(s) not shown; at most %zu are shown per file\n",
                     entry.first->path.c_str(), entry.second - kMaxPerFile, kMaxPerFile);
    }
}

inline double seconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}
