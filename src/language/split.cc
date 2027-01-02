// The split of a file: its statements become units (a statement with the
// comment lines before it, or a block), and a planner fills parts with them.
#include "language/split.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

#include "language/statements.h"
#include "parse/title.h"
#include "scan/lines.h"

namespace spice::language {

namespace {

using std::string;
using std::string_view;

// The lines of the original: where each starts. A lone CR ends a line, as
// the parser reads it. A place in the text is the start of a line, by its
// number; the number of lines is the end of the text.
class Lines {
  public:
    explicit Lines(string_view text) : size_(text.size()) {
        if (!text.empty()) starts_.push_back(0);
        for (std::size_t at = 0; at + 1 < text.size(); ++at) {
            bool lone_cr = text[at] == '\r' && text[at + 1] != '\n';
            if (text[at] == '\n' || lone_cr) starts_.push_back(at + 1);
        }
    }

    std::size_t count() const { return starts_.size(); }
    std::size_t byte(std::size_t line) const { return line < count() ? starts_[line] : size_; }
    SplitSize between(std::size_t start, std::size_t end) const {
        return {byte(end) - byte(start), end - start};
    }

  private:
    std::size_t size_;
    std::vector<std::size_t> starts_;
};

bool within(SplitSize size, SplitSize limit) {
    return size.bytes <= limit.bytes && size.lines <= limit.lines;
}

SplitSize operator+(SplitSize a, SplitSize b) { return {a.bytes + b.bytes, a.lines + b.lines}; }

// A piece of the text that stays in one file, unless it is a block that can
// be split inside: a statement with the comment lines before it and its `+`
// lines, or a block from those of its first statement to those of its last.
struct Unit {
    std::size_t start = 0;
    std::size_t end = 0;
    // A `.subckt` or a `.lib` section, which `.include` lines can stand inside
    // of: what it holds between its first statement and the one that closes it
    bool splits = false;
    std::size_t inside_start = 0;
    std::size_t inside_end = 0;
    std::vector<Unit> units;
    // A `.lib` section: its first and last statement stay in the file that
    // includes the parts, also when it is short
    bool is_section = false;
};

// A block that is open while the statements are read (Block::None: the text
// itself, around all the blocks)
struct Open {
    Block kind = Block::None;
    std::size_t start = 0;
    std::optional<std::size_t> inside; // where its second statement starts
    std::vector<Unit> units;

    // A statement starts at `at` in this block: the unit before it ends there.
    void statement(std::size_t at) {
        if (!inside) inside = at;
        if (!units.empty()) units.back().end = at;
    }

    // A unit that starts at `at` and stays whole; the next statement gives
    // its end.
    void unit(std::size_t at) {
        Unit added;
        added.start = added.end = at;
        units.push_back(std::move(added));
    }

    // The statement at `last` closes the block: the unit that the block is,
    // with what it holds when `.include` lines can stand for that.
    Unit close(std::size_t last) {
        statement(last);
        Unit block;
        block.start = block.end = start;
        if (kind == Block::Subckt || kind == Block::Lib) {
            block.splits = true;
            block.inside_start = inside.value_or(last);
            block.inside_end = last;
            block.units = std::move(units);
            block.is_section = kind == Block::Lib;
        }
        return block;
    }
};

// The blocks that are still open inside `open[at]` end with it. What they
// hold stays whole: it is one unit of `open[at]`.
void keep_whole_inside(std::vector<Open>& open, std::size_t at) {
    if (open.size() <= at + 1) return;
    std::size_t unclosed = open[at + 1].start;
    open.resize(at + 1);
    open[at].unit(unclosed);
}

// A text as the split sees it: line 1, the units, and the lines from the
// first `.alter` or `.end` on (from `tail`).
struct Scanned {
    std::vector<Unit> units;
    std::size_t tail = 0;
    // Where the first unit starts: line 1 is before it.
    std::size_t head() const { return units.empty() ? tail : units.front().start; }
};

Scanned scan(string_view text, const Lines& lines) {
    TextStatements read = read_statements(string(text));
    // Line 1 is the title, unless it starts a statement of a library
    string_view first_line = text.substr(0, line_len(text));
    std::vector<Statement>& statements = read.statements;
    bool title =
        statements.empty() || statements.front().first != 0 || !is_library_line(first_line);

    std::vector<Open> open(1);
    std::optional<std::size_t> tail;
    for (const Statement& s : statements) {
        if (title && s.first == 0) continue;
        std::size_t start = title && s.lead == 0 ? 1 : s.lead;
        bool at_top = open.size() == 1;
        if (at_top && (s.command == "alter" || s.command == "end")) {
            tail = start;
            break;
        }
        // The block that the statement closes: the innermost one of its kind
        std::optional<std::size_t> closed;
        for (std::size_t at = open.size(); s.closes != Block::None && at-- > 1;) {
            if (open[at].kind == s.closes) {
                closed = at;
                break;
            }
        }
        if (closed) {
            keep_whole_inside(open, *closed);
            Unit block = open.back().close(start);
            open.pop_back();
            open.back().units.push_back(std::move(block));
            continue;
        }
        open.back().statement(start);
        if (s.opens != Block::None) {
            Open opened;
            opened.kind = s.opens;
            opened.start = start;
            open.push_back(std::move(opened));
        } else {
            open.back().unit(start);
        }
    }
    Scanned scanned;
    scanned.tail = tail.value_or(lines.count());
    // A block that the text leaves open ends with the text
    keep_whole_inside(open, 0);
    open.front().statement(scanned.tail);
    scanned.units = std::move(open.front().units);
    return scanned;
}

// The names of the files of the copy of one file: the original without its
// extension (`stem`), and the extension with its dot
struct Names {
    string original;
    string stem;
    string extension;

    explicit Names(string_view name) : original(name), stem(name) {
        std::size_t dot = name.rfind('.');
        if (dot != string_view::npos && dot > 0) {
            stem = string(name.substr(0, dot));
            extension = string(name.substr(dot));
        }
    }

    // The file that includes the parts
    string top() const { return stem + ".split" + extension; }

    string part(std::size_t number) const {
        string digits = std::to_string(number);
        if (digits.size() < 3) digits.insert(0, 3 - digits.size(), '0');
        return stem + ".split." + digits + extension;
    }
};

// Fills the files of a plan: the file that includes the parts first
class Planner {
  public:
    Planner(const Names& names, string_view text, const Lines& lines, SplitSize limit,
            SplitPlan& plan)
        : names_(names), text_(text), lines_(lines), limit_(limit), plan_(plan) {
        plan_.files.push_back({names.top(), {}, {}});
    }

    void stand_in(const std::vector<Unit>& units, SplitFile& top);

    // The lines of the original from `start` to `end`
    void copy(std::size_t start, std::size_t end, SplitFile& to) const {
        to.text.append(text_.substr(lines_.byte(start), lines_.byte(end) - lines_.byte(start)));
        to.size = to.size + lines_.between(start, end);
    }

    // Notes what starts at `start`, of the size `size`, in the file `file`,
    // when it is longer than the limit.
    void long_piece(std::size_t file, std::size_t start, SplitSize size) {
        if (!within(size, limit_)) plan_.long_pieces.push_back({file, start + 1, size});
    }

  private:
    // The number of a new part, which `top` includes
    std::size_t part(SplitFile& top) {
        std::size_t number = plan_.files.size();
        string name = names_.part(number);
        top.text += ".include '" + name + "'\n";
        plan_.files.push_back({name,
                               "* " + name + ": a part of " + names_.original + ", which " +
                                   names_.top() + " includes with the other parts\n",
                               {}});
        return number;
    }

    const Names& names_;
    string_view text_;
    const Lines& lines_;
    SplitSize limit_;
    SplitPlan& plan_;
};

// Puts `units`, which follow one another in the text, into new parts, and
// writes to `top` what stands for them in the file that includes the parts:
// the `.include` lines, and of a block that is split its first and its last
// statement, around what stands for its inside.
void Planner::stand_in(const std::vector<Unit>& units, SplitFile& top) {
    // The part that takes the next unit, while it has room
    std::optional<std::size_t> filling;
    for (const Unit& unit : units) {
        SplitSize size = lines_.between(unit.start, unit.end);
        if (unit.splits && (!within(size, limit_) || unit.is_section)) {
            SplitSize first = lines_.between(unit.start, unit.inside_start);
            SplitSize last = lines_.between(unit.inside_end, unit.end);
            long_piece(0, unit.start, first + last);
            copy(unit.start, unit.inside_start, top);
            stand_in(unit.units, top);
            copy(unit.inside_end, unit.end, top);
            filling.reset();
            continue;
        }
        bool has_room = filling && within(plan_.files[*filling].size + size, limit_);
        if (!has_room) filling = part(top);
        long_piece(*filling, unit.start, size);
        copy(unit.start, unit.end, plan_.files[*filling]);
    }
}

} // namespace

SplitPlan split_plan(string_view path, string_view name, string_view text, SplitSize limit) {
    SplitPlan plan;
    Lines lines(text);
    SplitSize whole = lines.between(0, lines.count());
    if (within(whole, limit)) {
        plan.error = string(path) + " is within the limit (" + std::to_string(whole.bytes) +
                     " bytes, " + std::to_string(whole.lines) +
                     " lines): there is nothing to split";
        return plan;
    }
    Names names(name);
    Scanned scanned = scan(text, lines);
    Planner planner(names, text, lines, limit, plan);
    SplitFile middle;
    planner.stand_in(scanned.units, middle);
    planner.long_piece(0, scanned.tail, lines.between(scanned.tail, lines.count()));
    std::size_t head = scanned.head();
    // (line 1 has no end when it is the whole text: the note starts a line)
    std::size_t head_end = lines.byte(head);
    bool ends_its_line = head_end == 0 || text[head_end - 1] == '\n' || text[head_end - 1] == '\r';
    SplitFile& top = plan.files[0];
    planner.copy(0, head, top);
    top.text += string(ends_its_line ? "" : "\n") + "* " + names.top() + ": " + names.original +
                " in " + std::to_string(plan.files.size() - 1) +
                " parts that an editor takes (`netlist-lsp split`).\n"
                "* The parts are read in this order.\n" +
                middle.text;
    top.size = top.size + middle.size;
    planner.copy(scanned.tail, lines.count(), top);
    return plan;
}

bool is_split_file(string_view original, string_view file) {
    Names names(original);
    if (file == names.top()) return true;
    string prefix = names.stem + ".split.";
    if (file.size() <= prefix.size() + names.extension.size()) return false;
    if (file.substr(0, prefix.size()) != prefix) return false;
    if (file.substr(file.size() - names.extension.size()) != names.extension) return false;
    string_view number =
        file.substr(prefix.size(), file.size() - prefix.size() - names.extension.size());
    return number.find_first_not_of("0123456789") == string_view::npos;
}

string split_top(string_view file) {
    // (a part is `<stem>.split.<number><extension>`, of the original
    // `<stem><extension>`)
    const string_view split = ".split.";
    std::size_t at = file.rfind(split);
    if (at == string_view::npos || at == 0) return {};
    string_view after = file.substr(at + split.size());
    std::size_t digits = std::min(after.find_first_not_of("0123456789"), after.size());
    string_view extension = after.substr(digits);
    if (digits == 0 || (!extension.empty() && extension.front() != '.')) return {};
    Names original(string(file.substr(0, at)) + string(extension));
    if (!is_split_file(original.original, file) || file == original.top()) return {};
    return original.top();
}

} // namespace spice::language
