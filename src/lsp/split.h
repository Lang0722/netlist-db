// The command `netlist-lsp split`: a copy of a long file in parts, for an
// editor that does not take the whole file (VS Code gives its extensions no
// file of more than 50 MB).
//
// `big.sp` gives, beside it, the parts `big.split.001.sp`, `big.split.002.sp`,
// ... and the file `big.split.sp`, which includes them in their order.
// `big.sp` itself is only read. The engine plans the copy by the parser's
// rules (language/split.h), so that it is the same deck; here its files are
// written.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "language/split.h"

namespace spice::lsp {

// A piece of the original that is longer than the limit and stays whole
struct LongPiece {
    std::string file;     // the file of the copy that holds it
    std::size_t line = 0; // its first line in the original, from 1
    language::SplitSize size;
};

// What `split_file` did
struct SplitDone {
    std::string top; // the file that includes the parts
    std::size_t parts = 0;
    std::vector<LongPiece> long_pieces;
};

// Writes the copy of the file `path` in parts that hold at most `limit` of it
// each, beside it (so that a relative `.include` of the file finds the same
// file from a part), and leaves `path` as it is. A copy that is there is an
// error, unless `replace`: then its files are removed first. False with the
// reason in `error`.
bool split_file(const std::string& path, language::SplitSize limit, bool replace, SplitDone& done,
                std::string& error);

// The command `netlist-lsp split` with the arguments `args` after `split`.
// Its output: the path of the file that includes the parts, on one line, then
// what was done, for a person to read. False with the error in `out`.
bool split_command(const std::vector<std::string>& args, std::string& out);

} // namespace spice::lsp
