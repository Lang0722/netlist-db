// The lines of a file whose text the load gave to the parser with lines
// left out (an included DSPF without its parasitic lines, dspf/files.h):
// a `LineMap` gives the line of the file of each line of the text, so
// that every answer and diagnostic names the lines of the file.
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace spice::query {

// The line of the file of each line of a text: the runs of lines that
// follow each other in both, one entry for each run (so one for each
// place where lines were left out). A map with no line is that of a text
// that left none out: every line is itself.
class LineMap {
  public:
    // Adds the next line of the text: the line `file_line` of the file.
    void push(std::uint32_t file_line) {
        ++lines_;
        const bool follows =
            !runs_.empty() && runs_.back().file + (lines_ - runs_.back().text) == file_line;
        if (!follows) runs_.push_back({lines_, file_line});
    }

    // The lines of the text so far
    std::uint32_t lines() const { return lines_; }

    // The line of the file of the line `text_line` of the text. A line
    // after the text goes on from its last line; the line 0, "no line",
    // stays 0.
    std::uint32_t file_line(std::uint32_t text_line) const {
        auto after = [](std::uint32_t line, const Run& run) { return line < run.text; };
        const auto next = std::upper_bound(runs_.begin(), runs_.end(), text_line, after);
        if (text_line == 0 || next == runs_.begin()) return text_line;
        const Run& run = *(next - 1);
        return run.file + (text_line - run.text);
    }

    // Whether no line was left out: the line `k` of the text is the line
    // `k` of the file
    bool is_identity() const {
        return std::all_of(runs_.begin(), runs_.end(),
                           [](const Run& run) { return run.text == run.file; });
    }

  private:
    // Lines that follow each other in the text and in the file: from the
    // line `text` of the text, which is the line `file` of the file
    struct Run {
        std::uint32_t text = 0;
        std::uint32_t file = 0;
    };
    std::vector<Run> runs_;
    std::uint32_t lines_ = 0;
};

} // namespace spice::query
