// A copy of a long file in parts, for an editor that does not take the whole
// file (VS Code gives its extensions no file of more than 50 MB).
//
// `big.sp` gives the parts `big.split.001.sp`, `big.split.002.sp`, ... and
// the file `big.split.sp`, which includes them in their order; they go
// beside it, and `big.sp` itself is only read.
//
// The copy is the same deck: with each `.include` line of the copy replaced
// by its file, it is the text of the original, byte for byte (plus the
// comment lines that say what the files are). So a part ends only where an
// `.include` line can stand for what follows, by the statements of the text
// (statements.h):
//   - between two statements, never before a `+` line or inside lines that a
//     `\` joins; the comment lines before a statement stay with it;
//   - outside of the blocks. A `.subckt` that is too long for one part keeps
//     its first and its last statement in `big.split.sp`, with `.include`
//     lines between them for the parts of what is inside. So does every `.lib`
//     section, also a short one: a `.lib` call looks for the section in the
//     file that it names. Another block (`.if`, `.data`, `.prot`) stays whole,
//     also when it is too long: `SplitPlan::long_pieces` names it.
// The title line (line 1, unless the parser reads it as a statement of a
// library) stays line 1 of `big.split.sp`, and so do the lines from the first
// `.alter` or `.end` on, at its end. A part holds only lines of the original,
// after one comment line.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace spice::language {

// An amount of text. As a limit: the most that one part holds of the
// original (the lines that the split writes itself are not counted).
struct SplitSize {
    std::size_t bytes = 0;
    std::size_t lines = 0;
};

struct SplitFile {
    std::string name;
    std::string text;
    SplitSize size; // how much of the original it holds
};

// A piece of the original that is longer than the limit and stays whole
struct SplitLong {
    std::size_t file = 0; // the file of the copy that holds it
    std::size_t line = 0; // its first line in the original, from 1
    SplitSize size;
};

struct SplitPlan {
    // The file that includes the parts, then the parts in the order of the
    // text; none when `error` says why
    std::vector<SplitFile> files;
    std::vector<SplitLong> long_pieces;
    std::string error;
};

// The copy of `text`, the file `name` (no folder; `path` is how its user
// names it), in parts that hold at most `limit` of it each. A text within
// the limit has no copy.
SplitPlan split_plan(std::string_view path, std::string_view name, std::string_view text,
                     SplitSize limit);

// Whether `file` is the name of a file that a split of `original` writes
bool is_split_file(std::string_view original, std::string_view file);

// The name of the file that includes the parts, when `file` is the name of a
// part (`big.split.004.sp` gives `big.split.sp`); empty for another name
std::string split_top(std::string_view file);

} // namespace spice::language
