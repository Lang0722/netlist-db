// Texts after the changes of the editor.
#include "lsp/changes.h"

#include <algorithm>
#include <cstddef>
#include <string_view>

#include "lsp/columns.h"
#include "lsp/protocol.h"

namespace spice::lsp {

namespace {

struct Change {
    Position start;
    Position end;
    std::string_view text;
};

bool is_after(Position a, Position b) {
    return a.line != b.line ? a.line > b.line : a.character > b.character;
}

// Finds the bytes of places of a text, each one at the place before it or
// after it
class Finder {
  public:
    explicit Finder(std::string_view text) : text_(text) {}

    std::size_t byte_of(Position at) {
        for (; line_ < at.line; ++line_) {
            std::size_t end = text_.find('\n', start_);
            // (the text has no such line: its end)
            if (end == std::string_view::npos) return text_.size();
            start_ = end + 1;
        }
        std::string_view line = text_.substr(start_, text_.find('\n', start_) - start_);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        return start_ + byte_column(line, at.character);
    }

  private:
    std::string_view text_;
    std::uint32_t line_ = 0;
    std::size_t start_ = 0; // of the line
};

// `text` with `changes`, the last one in the text first, which all count in
// `text`
std::string with(const std::string& text, const std::vector<Change>& changes) {
    std::size_t length = text.size();
    for (const Change& change : changes) length += change.text.size();
    std::string made;
    made.reserve(length);
    Finder finder(text);
    std::size_t done = 0; // of `text`
    for (auto change = changes.rbegin(); change != changes.rend(); ++change) {
        std::size_t start = std::max(done, finder.byte_of(change->start));
        made.append(text, done, start - done).append(change->text);
        done = std::max(start, finder.byte_of(change->end));
    }
    made.append(text, done, std::string::npos);
    return made;
}

} // namespace

std::string changed_text(const std::string& text, const std::vector<Value>& changes) {
    const std::string* before = &text;
    std::string made;
    // The changes of one step of the user (at several cursors, or all that a
    // search found) come from the end of the text to its beginning. Each one
    // counts in the text as it was before the step too, so a long text is
    // copied once for all of them.
    std::vector<Change> step;
    auto end_step = [&] {
        if (step.empty()) return;
        made = with(*before, step);
        before = &made;
        step.clear();
    };
    for (const Value& value : changes) {
        const std::string* put = value["text"].string();
        if (put == nullptr) continue;
        const Value& range = value["range"];
        Change change;
        change.text = *put;
        if (!position_of(range["start"], change.start) || !position_of(range["end"], change.end)) {
            step.clear();
            before = put;
            continue;
        }
        if (!step.empty() && is_after(change.end, step.back().start)) end_step();
        step.push_back(change);
    }
    end_step();
    if (before != &made) return *before;
    return made;
}

} // namespace spice::lsp
