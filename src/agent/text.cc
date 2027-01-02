// `circuit_text`: the lines of a cell, or those around a device, as they stand in the file.
#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>

#include "agent/answers.h"
#include "text/chars.h"
#include "text/decode.h"
#include "view/file_lines.h"

namespace spice::agent {

using std::size_t;
using std::string;
using std::string_view;

namespace {

constexpr size_t kMostLines = 400;      // in one answer
constexpr size_t kMostOfOneLine = 2000; // letters
constexpr std::uint32_t kAround = 3;    // lines above a device

// Where the lines are; `last` is 0 for the end of the file
struct Range {
    string file;
    std::uint32_t first = 1, last = 0;
};

bool range_of(Bench& bench, const string* name, Range& range, string& fault) {
    view::Navigator& in = bench.navigator();
    string path = bench.level();
    Value level;
    range.file = bench.file();
    if (name != nullptr) {
        view::Named found;
        if (!bench.find(*name, bench.level(), found, fault)) return false;
        if (found.what == view::Named::What::Net) {
            fault = *name + " is a net. circuit_net tells what is on it.";
            return false;
        }
        // (a device of a PDK is a cell, too: what somebody wants to see is its line)
        if (found.what == view::Named::What::Element &&
            !(view::is_block(found.kind) && found.has_level)) {
            Value answer;
            if (!read_answer(in.element(found.at, found.name), answer, fault) ||
                !read_answer(in.children(found.at, 0), level, fault)) {
                return false;
            }
            const Value& element = answer["element"];
            const Value& home = element.has("file") ? element["file"] : level["file"];
            if (home.string() != nullptr) range.file = *home.string();
            const auto line = static_cast<std::uint32_t>(number_of(element["line"]));
            range.first = line > kAround ? line - kAround : 1;
            range.last = range.first + 7;
            return true;
        }
        path = found.level();
    }
    if (!read_answer(in.children(path, 0), level, fault)) return false;
    if (const string* file = level["file"].string()) {
        range.file = *file;
        range.first = static_cast<std::uint32_t>(number_of(level["line"]));
        range.last = static_cast<std::uint32_t>(number_of(level["end"]));
    }
    return true;
}

string line_text(std::uint32_t number, string_view line) {
    char place[16];
    std::snprintf(place, sizeof place, "%6u\t", static_cast<unsigned>(number));
    string text = to_utf8(string(line));
    if (text.size() > kMostOfOneLine) {
        size_t end = kMostOfOneLine;
        while (end > 0 && continues_character(text[end])) --end;
        text = text.substr(0, end) + " … (" + whole(text.size()) + " letters)";
    }
    return place + text;
}

} // namespace

bool text_of_cell(Bench& bench, const Given& given, string& text) {
    Range range;
    if (!range_of(bench, given.text("path"), range, text)) return false;
    const std::uint64_t from = range.first + given.number("first", 1) - 1;
    Texts lines;
    std::uint32_t last = range.first;
    size_t size = 0;
    string error;
    const bool is_read = view::for_each_line(
        range.file,
        [&](std::uint32_t number, string_view line) {
            if (number < range.first) return true;
            last = number;
            if (number == from + lines.size() && lines.size() < kMostLines &&
                size < kMostLetters - 2500) {
                lines.push_back(line_text(number, line));
                size += lines.back().size() + 1;
            }
            return number != range.last;
        },
        error);
    if (!is_read) {
        text = bench.file_name(range.file) + " cannot be read: " + error;
        return false;
    }
    if (lines.empty()) {
        text = "It has only " + count(last - range.first + 1, "line") + ".";
        return false;
    }
    const std::uint64_t to = from + lines.size() - 1;
    text = bench.place(range.file, from) + " to " + std::to_string(to);
    if (to < last) {
        text += " of " + std::to_string(last) +
                " (go on with first: " + std::to_string(to - range.first + 2) + ")";
    }
    text += "\n" + joined(lines, "\n");
    return true;
}

} // namespace spice::agent
