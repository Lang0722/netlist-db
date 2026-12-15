// The small values that name the parts of a loaded deck: a definition, a
// line of a file, a text of a file, a range of a list.
//
// "No value" is a value of the type, as for `Span` in the parse tree:
// `kNoSym`, `kNoDef`.
#pragma once

#include <cstddef>
#include <cstdint>

#include "query/interner.h"

namespace spice::query {

// "No name", where a name is optional (the model of an element)
constexpr Sym kNoSym{UINT32_MAX};

// A definition: the top level (`kRoot`) or one `.subckt` or `.macro`. An
// index in `Database::defs`.
struct DefId {
    std::uint32_t index = 0;

    bool operator==(DefId other) const { return index == other.index; }
    bool operator!=(DefId other) const { return index != other.index; }
    bool operator<(DefId other) const { return index < other.index; }
};

// The statements of the top level: a definition with no name
constexpr DefId kRoot{0};
// "No definition", where a definition is optional
constexpr DefId kNoDef{UINT32_MAX};
// The name of `kRoot` in answers
constexpr const char* kRootName = "(top level)";

// A line of a loaded file: an index in `Database::files`, and the line
// (from 1; 0 is "no line").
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

} // namespace spice::query
