// The regions of a text that an editor can fold: a block from the statement
// that opens it to the line before the one that closes it, a statement of
// several lines, and a run of comment lines. They come from the statements of
// the text (statements.h), not from a parse, so a text with errors folds too.
//
// An editor shows a limited number of folds (VS Code: 5000, at most 65000),
// and of more it keeps the first ones: the folds of a long deck would stop in
// the middle of the text. `within` chooses which ones to give for a limit.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace spice::language {

enum class FoldKind { Block, Statement, Comment };

// Lines `start` to `end` (from 0, both inside; line `start` stays shown)
struct Fold {
    std::uint32_t start = 0;
    std::uint32_t end = 0;
    FoldKind kind = FoldKind::Block;
    std::uint32_t depth = 0; // a block: the number of blocks open around it
};

// The folds of `text`, a file as written, by their start line; a line starts
// one fold: of a block and its first statement (`.data d a` with its `+`
// lines), the longer one, and the block when they end on one line.
std::vector<Fold> folds_of(std::string text);

// `folds` for an editor that shows at most `limit` of them, in their order.
// When they are more, those that hide the most are kept, and a kind of fold
// is there in the whole text or not at all, as far as the limit allows:
//   1. the blocks, the outermost first (when the blocks of one depth are more
//      than the limit leaves, the first ones of the text);
//   2. the statements and the runs of comment lines, the longest first: all
//      those of one length, or none of that length and none shorter.
std::vector<Fold> within(std::vector<Fold> folds, std::size_t limit);

} // namespace spice::language
