// The file line of each line of a text that left lines out (an included DSPF
// without its parasitic lines), so that answers name the lines of the file.
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace spice::query {

// One entry per run of lines that follow each other in both (so one per gap).
// An empty map is the identity.
class LineMap {
  public:
    // Adds the next line of the text, which is `file_line` of the file.
    void push(std::uint32_t file_line) {
        ++lines_;
        const bool follows =
            !runs_.empty() && runs_.back().file + (lines_ - runs_.back().text) == file_line;
        if (!follows) runs_.push_back({lines_, file_line});
    }

    std::uint32_t lines() const { return lines_; }

    // A line past the text goes on from its last run; line 0 ("no line")
    // stays 0.
    std::uint32_t file_line(std::uint32_t text_line) const {
        auto after = [](std::uint32_t line, const Run& run) { return line < run.text; };
        const auto next = std::upper_bound(runs_.begin(), runs_.end(), text_line, after);
        if (text_line == 0 || next == runs_.begin()) return text_line;
        const Run& run = *(next - 1);
        return run.file + (text_line - run.text);
    }

    // No line was left out
    bool is_identity() const {
        return std::all_of(runs_.begin(), runs_.end(),
                           [](const Run& run) { return run.text == run.file; });
    }

  private:
    // From text line `text`, which is file line `file`
    struct Run {
        std::uint32_t text = 0;
        std::uint32_t file = 0;
    };
    std::vector<Run> runs_;
    std::uint32_t lines_ = 0;
};

} // namespace spice::query
