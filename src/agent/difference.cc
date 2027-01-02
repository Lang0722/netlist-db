#include "agent/difference.h"

#include <algorithm>
#include <map>
#include <set>
#include <string_view>
#include <vector>

#include "agent/lines.h"
#include "agent/rows.h"
#include "text/chars.h"
#include "view/changes.h"
#include "view/kinds.h"

namespace spice::agent {

using std::size_t;
using std::string;
using std::string_view;

namespace {

constexpr size_t kMostCells = 60;
constexpr size_t kMostRows = 60; // of one cell among several
constexpr size_t kMostNames = 100;

// `50u → 60u`; what one version does not have is `none`
string step(const string& was, const string& now) {
    return (was.empty() ? "none" : was) + " → " + (now.empty() ? "none" : now);
}

// A value of the netlist, without the quotes of a list
string value_of(const Value& text) {
    const string written = text_of(text);
    if (written.empty() || written.find(' ') != string::npos) return written;
    return value_text(text, Value());
}

// `g pd_n → pdb`, `pin 1 a → b`. `way`: what the old net is called now
string pin_change(const Value& pin, bool is_block) {
    const string name = text_of(pin[0]), now_called = text_of(pin[3]);
    const bool is_plain = !is_block && !name.empty() && !is_ascii_digit(name[0]);
    return (is_plain ? "" : "pin ") + name + " " +
           step(text_of(pin[1]) + (now_called.empty() ? "" : " (now called " + now_called + ")"),
                text_of(pin[2]));
}

// `d=y g=a s=vss b=vss nch w=5u l=0.1u`, an element that only one version has
string about_one(const Value& row) {
    Texts words;
    const std::vector<Value>& pins = row["on"].elements();
    const bool is_named = std::any_of(pins.begin(), pins.end(), [](const Value& pin) {
        const string name = text_of(pin[0]);
        return !name.empty() && !is_ascii_digit(name[0]);
    });
    for (const Value& pin : pins) {
        words.push_back((is_named ? text_of(pin[0]) + "=" : "") + text_of(pin[1]));
    }
    words.push_back(text_of(row["about"]));
    return joined(words, " ");
}

string row_text(const Value& row, const Bench& bench) {
    const string is = text_of(row["is"]), name = text_of(row["element"]), was = text_of(row["was"]);
    const bool is_block = text_of(row["kind"]) == "block",
               has_name = !was.empty() && !equals_ignore_case(was, name),
               is_here = !row.has("file") || text_of(row["file"]) == bench.file();
    const std::uint64_t line = number_of(row["line"]);
    const string place = line == 0 ? ""
                         : is_here ? "line " + std::to_string(line)
                                   : bench.place_of(row);
    string text = is + " " + (has_name ? step(was, name) : name) + in_brackets({place});
    if (is == "new" || is == "gone") return text + ": " + about_one(row);
    Texts all;
    if (row.has("of")) {
        all.push_back((is_block ? "cell " : "model ") +
                      step(text_of(row["of"][0]), text_of(row["of"][1])));
    }
    for (const Value& one : row["values"].elements()) {
        all.push_back(text_of(one[0]) + " " + step(value_of(one[1]), value_of(one[2])));
    }
    for (const Value& one : row["pins"].elements()) all.push_back(pin_change(one, is_block));
    if (is_yes(row["layout"])) all.emplace_back("values of the layout");
    return text + (all.empty() ? "" : ": ") + joined(all, "; ");
}

string names_in(const Value& list) {
    Texts names;
    for (const Value& one : list.elements()) names.push_back(text_of(one));
    return joined(names, " ");
}

string name_of_cell(const Value& change) {
    const string cell = text_of(change["cell"]);
    return cell.empty() ? "the top level" : cell;
}

// What is different in the pins and the parameters of a cell
Texts head_of(const Value& change) {
    Texts lines;
    if (const Value& ports = change["ports"]; !ports.is_null()) {
        Texts all;
        if (const string names = names_in(ports["new"]); !names.empty()) {
            all.push_back("new " + names);
        }
        if (const string names = names_in(ports["gone"]); !names.empty()) {
            all.push_back("gone " + names);
        }
        for (const Value& one : ports["renamed"].elements()) {
            all.push_back(step(text_of(one[1]), text_of(one[2])));
        }
        if (is_yes(ports["order"])) all.emplace_back("another order");
        lines.push_back("  ports: " + joined(all));
    }
    for (const Value& one : change["defaults"].elements()) {
        lines.push_back("  parameter " + text_of(one[0]) + " " +
                        step(value_of(one[1]), value_of(one[2])));
    }
    return lines;
}

// The line above the differences of a cell: `Cell inv (X1, 3 copies): 4 differences`
string title_of(const Value& change) {
    const string cell = text_of(change["cell"]), path = text_of(change["path"]),
                 was = text_of(change["was"]);
    const std::uint64_t copies = number_of(change["copies"]);
    return (cell.empty() ? "The top level" : "Cell " + cell) +
           in_brackets({path, copies > 1 ? count(copies, "copy", "copies") : "",
                        was.empty() ? "" : "it was " + was}) +
           ": " + count(number_of(change["count"]) + head_of(change).size(), "difference");
}

// Those of its elements from `first` on in at most `most` rows, those that are alike in one
Texts rows_of(const Value& change, size_t first, size_t most, const Bench& bench) {
    constexpr size_t kMostAtOnce = 1000;
    const std::vector<Value>& rows = change["rows"].elements();
    Texts lines;
    for (size_t k = first - 1; k < rows.size() && lines.size() < kMostAtOnce; ++k) {
        lines.push_back("  " + row_text(rows[k], bench));
    }
    Texts told = with_rows(lines);
    if (told.size() > most || (!told.empty() && fitting(told) < told.size())) {
        lines.resize(std::min(most, fitting(lines)));
        told = with_rows(lines);
    }
    const size_t all = std::max<size_t>(rows.size(), number_of(change["count"])),
                 next = first + lines.size();
    if (next <= all) {
        const string cell = text_of(change["cell"]);
        told.push_back("  … and " + whole(all - next + 1) + " more" +
                       (next > rows.size() ? ""
                                           : " (go on with cell: " + (cell.empty() ? "top" : cell) +
                                                 ", first: " + std::to_string(next) + ")"));
    }
    return told;
}

// Of the whole netlist: parameters, models, commands
Texts commands_of(const Value& changes) {
    Texts lines;
    for (const Value& one : changes["params"].elements()) {
        const string name = text_of(one[0]);
        lines.push_back((name.rfind("model ", 0) == 0 ? "" : "parameter ") + name + " " +
                        step(value_of(one[1]), value_of(one[2])));
    }
    for (const Value& one : changes["lines"].elements()) {
        lines.push_back("line " + step(text_of(one[0]), text_of(one[1])));
    }
    return lines;
}

Texts names_of_cells(const Value& list, const char* words) {
    Texts names;
    for (const Value& one : list.elements()) names.push_back(name_of_cell(one));
    return names.empty() ? names : Texts{string(words) + ": " + first_of(names, kMostNames)};
}

// What is different in the cell with this name, or with this name before; null: nothing
const Value* change_in(const Value& changes, const string& cell) {
    const Value* was = nullptr;
    for (const Value& change : changes["cells"].elements()) {
        const bool is_top = text_of(change["cell"]).empty();
        if (equals_ignore_case(name_of_cell(change), cell) ||
            (is_top && is_one_of(cell, {"top"}))) {
            return &change;
        }
        if (equals_ignore_case(text_of(change["was"]), cell)) was = &change;
    }
    return was;
}

// One cell alone. It can be named by an instance, too
bool one_cell(Bench& bench, const Value& changes, const Part& part, Lines& lines, string& fault) {
    string cell = part.cell;
    const Value* change = change_in(changes, cell);
    const auto is_in = [&](const char* list) {
        const std::vector<Value>& all = changes[list].elements();
        return std::any_of(all.begin(), all.end(), [&](const Value& one) {
            return equals_ignore_case(name_of_cell(one), cell);
        });
    };
    if (change == nullptr && is_in("gone")) {
        lines.add(cell + " is gone: only the older netlist has this cell.");
        return true;
    }
    if (change == nullptr) {
        string path;
        Value level;
        if (!bench.find_level(&cell, path, fault) ||
            !read_answer(bench.navigator().children(path, 0), level, fault)) {
            return false;
        }
        cell = name_of_cell(level);
        change = change_in(changes, cell);
    }
    if (change == nullptr && is_in("new")) {
        lines.add(cell + " is new: the older netlist does not have this cell.");
        return true;
    }
    if (change == nullptr) {
        Texts names;
        for (const Value& one : changes["cells"].elements()) names.push_back(name_of_cell(one));
        lines.add("Nothing is different in " + cell + "." +
                  (names.empty() ? "" : " It is in: " + first_of(names, kMostNames)));
        return true;
    }
    if (!starts_in(part.first, (*change)["rows"].elements().size(), fault)) return false;
    lines.add(title_of(*change))
        .add(head_of(*change))
        .add(rows_of(*change, part.first, 1000, bench));
    return true;
}

// All cells. When that is too much, first how much is different in each, and then what there is
// room for
void all_cells(const Bench& bench, const Value& changes, Lines& lines) {
    const std::vector<Value>& all = changes["cells"].elements();
    Texts cells, titles;
    size_t size = 0;
    for (const Value& change : all) {
        titles.push_back(title_of(change));
        if (cells.size() == kMostCells) continue;
        Lines one;
        one.add(titles.back()).add(head_of(change)).add(rows_of(change, 1, kMostRows, bench));
        cells.push_back(one.text());
        size += cells.back().size() + 1;
    }
    constexpr size_t kRoom = kMostLetters * 3 / 4; // (beside new cells and commands)
    if (size > kRoom || cells.size() < all.size()) {
        lines.add("Cells in which something is different (with cell it tells all of one):");
        lines.add(Texts(titles.begin(), titles.begin() + static_cast<std::ptrdiff_t>(
                                                             std::min(titles.size(), kMostNames))));
        if (titles.size() > kMostNames) {
            lines.add("… and " + whole(titles.size() - kMostNames) + " more cells");
        }
        lines.add("In the first ones:");
        cells.resize(fitting(cells, kMostLetters / 2));
    }
    lines.add(cells);
}

} // namespace

bool difference_text(Bench& bench, const Earlier& was, const Part& part, string& text) {
    Value changes, old_checks, checks;
    if (!read_answer(view::changes(was.netlist.navigator(), bench.navigator(), was.texts), changes,
                     text)) {
        return false;
    }
    Lines lines, said;
    lines.add(bench.file_name(bench.file()) + ", compared with " + was.name + " (was → now):");
    if (!part.cell.empty()) {
        if (!one_cell(bench, changes, part, said, text)) return false;
        text = lines.add(said.lines()).text();
        return true;
    }
    all_cells(bench, changes, said);
    said.add(names_of_cells(changes["new"], "New cells"));
    said.add(names_of_cells(changes["gone"], "Cells that are gone"));
    said.add(commands_of(changes));
    if (said.is_empty()) said.add("The circuit is the same.");
    if (!read_answer(was.netlist.navigator().checks("", true), old_checks, text) ||
        !read_answer(bench.navigator().checks("", true), checks, text)) {
        return false;
    }
    text = lines.add(said.lines()).add(news_of_checks(old_checks, checks, bench)).text();
    return true;
}

// The kinds of checks of which an answer does not have all rows. The first ones of two netlists
// can be others, and so they tell nothing
static std::set<string> cut_kinds(const Value& checks) {
    std::map<string, std::uint64_t> rows;
    for (const Value& check : checks["rows"].elements()) ++rows[text_of(check["kind"])];
    std::set<string> cut;
    for (const auto& [kind, count] : checks["kinds"].members()) {
        if (rows[kind] < number_of(count)) cut.insert(kind);
    }
    return cut;
}

string news_of_checks(const Value& was, const Value& now, const Bench& bench) {
    constexpr size_t kMost = 12;
    // What only an operating point tells says nothing when one of the two has none
    const bool are_alike = is_yes(was["hasPoint"]) == is_yes(now["hasPoint"]);
    std::set<string> cut = cut_kinds(was);
    cut.merge(cut_kinds(now));
    const auto counts = [&](const Value& check) {
        const string kind = text_of(check["kind"]);
        return cut.count(kind) == 0 &&
               (are_alike || !is_one_of(kind, {"saturation", "bulk_current"}));
    };
    // (not by its line: a line above it can be new)
    const auto key_of = [](const Value& check) {
        string key;
        for (const char* part : {"kind", "cell", "element", "net", "title"}) {
            key += ascii_lower(text_of(check[part])) + "\t";
        }
        return key;
    };
    const auto only_in = [&](const Value& one, const Value& other) {
        std::set<string> known;
        for (const Value& check : other["rows"].elements()) known.insert(key_of(check));
        Texts lines;
        for (const Value& check : one["rows"].elements()) {
            if (counts(check) && known.count(key_of(check)) == 0) {
                lines.push_back("- " + check_line(check, bench));
            }
        }
        return lines;
    };
    Lines said;
    const auto add = [&](const string& words, const Texts& all) {
        if (all.empty()) return;
        said.add(words);
        Texts lines = with_rows(all);
        const size_t more = lines.size() - std::min(lines.size(), kMost);
        lines.resize(lines.size() - more);
        if (more > 0) lines.push_back("- … and " + whole(more) + " more");
        said.add(lines);
    };
    const Texts added = only_in(now, was), gone = only_in(was, now);
    add("The checks find " + whole(added.size()) + " new:", added);
    add("Gone from the checks: " + whole(gone.size()), gone);
    if (said.is_empty()) said.add("The checks find nothing new.");
    Texts unknown;
    for (const string& kind : cut) {
        unknown.push_back(check_kind(kind) + " (" + whole(number_of(was["kinds"][kind])) +
                          " before, " + whole(number_of(now["kinds"][kind])) + " now)");
    }
    if (!unknown.empty()) {
        said.add("Not compared, as there are too many of them: " + joined(unknown));
    }
    return said.text();
}

} // namespace spice::agent
