// The small values that name the parts of a loaded deck. "No value" is a
// value of the type: `kNoSym`, `kNoDef`.
#pragma once

#include <cstddef>
#include <cstdint>

#include "text/interner.h"

namespace spice::query::old {

constexpr Sym kNoSym{UINT32_MAX};

// An index in `Database::defs`: the top level (`kRoot`), a `.subckt` or `.macro`
struct DefId {
    std::uint32_t index = 0;

    bool operator==(DefId other) const { return index == other.index; }
    bool operator!=(DefId other) const { return index != other.index; }
    bool operator<(DefId other) const { return index < other.index; }
};

constexpr DefId kRoot{0}; // the top level: a definition with no name
constexpr DefId kNoDef{UINT32_MAX};
// The name of `kRoot` in answers
constexpr const char* kRootName = "(top level)";

// An element line: its definition and its index there; `holder` kNoDef: none
struct ElemAt {
    DefId holder = kNoDef;
    std::uint32_t elem = 0;

    bool is_set() const { return holder != kNoDef; }
    bool operator==(ElemAt other) const { return holder == other.holder && elem == other.elem; }
};

// An index in `Database::files`, and a line from 1 (0: no line)
struct LocIdx {
    std::uint32_t file = 0;
    std::uint32_t line = 0;

    bool operator==(LocIdx other) const { return file == other.file && line == other.line; }
};

// The bytes [start, end) of the text of `Database::files[file]`
struct TextRef {
    std::uint32_t file = 0;
    std::uint32_t start = 0;
    std::uint32_t end = 0;
};

// A range [start, end) of a list of a Def
struct Range32 {
    std::uint32_t start = 0;
    std::uint32_t end = 0;

    std::size_t size() const { return end - start; }
};

} // namespace spice::query::old
