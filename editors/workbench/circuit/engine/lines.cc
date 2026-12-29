// What stands in a line of a text: the cell that holds it, and the element. The rules are those of ../text.js, which reads the text of
// the editor. But VS Code hands a text of more than 50 MB to no plugin: then the engine is asked, which has read the file.
#include "navigator.h"
#include "spice/text.h"
#include "text/chars.h"
#include "text/line_map.h"

namespace view {

using namespace spice;
using std::size_t;
using std::string;
using std::string_view;

namespace {

// A line of a text, from which one goes up and down
struct Line {
    string_view text;
    size_t start = 0;
    std::uint32_t number = 1; // in the file

    size_t end() const { return std::min(text.find('\n', start), text.size()); }
    string_view words() const { return trim(text.substr(start, end() - start)); }
    bool up() {
        if (start == 0) return false;
        start = start == 1 ? 0 : text.rfind('\n', start - 2) + 1; // (npos + 1 is 0)
        --number;
        return true;
    }
    bool down() {
        if (end() + 1 >= text.size()) return false;
        start = end() + 1;
        ++number;
        return true;
    }
    bool to(std::uint32_t line) {
        while (number < line) if (!down()) return false;
        return number == line;
    }
    bool is_nothing() const { const string_view all = words(); return all.empty() || all[0] == '*' || all[0] == '$'; } // empty, or a comment
};

// The innermost cell whose text has a part of the line, with its `.subckt` and `.ends` lines
const Subckt* innermost(const Scope& scope, const Line& line) {
    for (const Subckt& cell : scope.subckts) {
        if (cell.text.end() <= line.start) continue; // (it ends with the line break)
        if (cell.text.start > line.end()) break;
        const Subckt* inner = innermost(cell.body, line);
        return inner != nullptr ? inner : &cell;
    }
    return nullptr;
}

// The comments above a cell belong to it. (But the first line is the title)
Line head_of(const Line& line) {
    Line at = line;
    for (int n = 0; n < 40 && line.number > 1; ++n) {
        const string_view words = at.words(), command = words.substr(0, words.find_first_of(" \t"));
        if (equals_ignore_case(command, ".subckt") || equals_ignore_case(command, ".macro")) return at;
        if (!at.is_nothing() || !at.down()) break;
    }
    return line;
}

// The first line of a statement: a `+` goes on with the line above, also behind comments
Line start_of(Line line) {
    while (!line.words().empty() && line.words()[0] == '+') {
        if (!line.up()) break;
        while (line.is_nothing() && line.up()) {}
    }
    return line;
}

// Goes to the line with these words that is nearest; false: none is near
bool go_to(Line& line, string_view words) {
    Line above = line, below = line;
    bool has_above = true, has_below = true;
    auto fits = [&](const Line& one) {
        const string_view own = one.words();
        return own.size() == words.size() && std::equal(own.begin(), own.end(), words.begin(), [](char a, char b) { return a == b || (a == '\t' && b == ' '); });
    };
    for (int k = 0; k < 1000 && (has_above || has_below); ++k) {
        if (has_above && fits(above)) return line = above, true;
        if (has_below && fits(below)) return line = below, true;
        has_above = has_above && above.up();
        has_below = has_below && below.down();
    }
    return false;
}

} // namespace

string Navigator::line(string_view path, std::uint32_t number, const string& words) const {
    for (const auto& file : session_.deck().files) {
        if (usual_path(file->path) != path) continue;
        // (of an extracted netlist the parasitic lines were left out: then it is the cell of the line above them)
        std::uint32_t own = number;
        const auto map = session_.line_maps().find(file.get());
        if (map != session_.line_maps().end()) for (std::uint32_t k = number; (own = map->second.text_line(k)) == 0 && k > 1;) --k;
        const bool is_left_out = map != session_.line_maps().end() && map->second.file_line(own) != number;
        Line at{file->text, 0, file->first_line};
        if (own < at.number || !at.to(own)) continue; // (a section of a library is one text)
        if (!words.empty() && !is_left_out && !go_to(at, trim(decode_text(words).text))) return error_text("the text was changed here");
        // Of the lines that a `\` joins, the first one has the text of all
        for (const TextJoins::Piece& piece : file->joins.pieces) {
            if (piece.line + file->first_line != at.number) continue;
            while (at.start > piece.joined) at.up();
            break;
        }
        JsonWriter out;
        out.begin_object();
        const auto write = [&](const char* key, string_view name, std::uint32_t line) {
            out.key(key);
            out.begin_object();
            out.string("name", name);
            out.number("line", session_.loc(file.get(), line).line);
            out.end_object();
        };
        if (const Subckt* cell = innermost(file->root, head_of(at))) write("cell", text_of(file->text, cell->name), cell->text.line);
        const Line start = start_of(at);
        const string_view first = start.words(), name = first.substr(0, first.find_first_of(" \t'\"=(),"));
        if (!is_left_out && !name.empty() && is_ascii_letter(name[0])) write("element", name, start.number);
        out.end_object();
        return out.take();
    }
    return error_text("the netlist does not have this line");
}

} // namespace view
