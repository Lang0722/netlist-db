// What the tools share: the text for stdout, the diagnostics of a netlist and
// the problems of a circuit, and a clock.
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "spice/circuit.h"
#include "spice/netlist.h"

// The text for stdout, until `flush`: one write for many short lines.
inline std::string g_out;

inline void flush() {
    std::fwrite(g_out.data(), 1, g_out.size(), stdout);
    std::fflush(stdout);
    g_out.clear();
}

inline void print(const std::string& text) {
    g_out += text;
    if (g_out.size() > (1u << 16)) flush();
}

// On stderr, at most 100 per file, with a note when one is an error.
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
        std::fprintf(stderr,
                     "%s: %zu more diagnostic(s) not shown; at most %zu are shown per file\n",
                     entry.first->path.c_str(), entry.second - kMaxPerFile, kMaxPerFile);
    }
    if (netlist.has_errors) {
        std::fprintf(stderr, "(the netlist has errors: see the messages above)\n");
    }
}

// `error: deck.sp:12: X1.M1: L: ...`
inline std::string problem_text(const spice::ElabProblem& p) {
    std::string text = p.is_error ? "error: " : "warning: ";
    text += p.file->path + ":" + std::to_string(p.at.line) + ": ";
    if (!p.path.empty()) text += p.path + ": ";
    if (!p.value.empty()) text += p.value + ": ";
    text += p.message;
    if (p.lines > 1) text += " (" + std::to_string(p.lines) + " lines)";
    if (p.count > p.lines) text += " (" + std::to_string(p.count) + " times)";
    return text;
}

// On stderr
inline void print_far_reads(const spice::Circuit& circuit) {
    for (const spice::FarRead& far : circuit.far_reads) {
        std::fprintf(stderr, "warning: %s\n", far.message().c_str());
    }
}

inline double seconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}
