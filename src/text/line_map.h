// The file line of each line of a text that left lines out (an included DSPF
// without its parasitic lines), so that answers name the lines of the file.
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace spice {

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

    // The line of the text that file line `file_line` is; 0 for a line that
    // was left out
    std::uint32_t text_line(std::uint32_t file_line) const {
        auto after = [](std::uint32_t line, const Run& run) { return line < run.file; };
        const auto next = std::upper_bound(runs_.begin(), runs_.end(), file_line, after);
        if (file_line == 0 || next == runs_.begin()) return 0;
        const Run& run = *(next - 1);
        const std::uint32_t line = run.text + (file_line - run.file);
        const std::uint32_t end = next == runs_.end() ? lines_ + 1 : next->text;
        return line < end ? line : 0;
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

} // namespace spice
