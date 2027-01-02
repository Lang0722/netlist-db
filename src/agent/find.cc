// `circuit_find`: where something is, by a part of its name. And of a cell all places that use it.
#include <algorithm>
#include <string>
#include <vector>

#include "agent/answers.h"
#include "agent/lines.h"
#include "query/instances_of.h"
#include "text/chars.h"

namespace spice::agent {

using std::size_t;
using std::string;

namespace {

constexpr size_t kMost = 100;
constexpr size_t kMostBesides = 40; // others, when the cell of this name is told

// How a list goes on that has `all` entries and ends with the one `last` here
string rest_text(size_t last, std::uint64_t all) {
    return last >= all ? ""
                       : "… and " + whole(all - last) +
                             " more (go on with first: " + std::to_string(last + 1) + ")";
}

// Where a cell is used: the places from the one `first` on
bool uses_of(Bench& bench, const string& path, size_t first, Lines& lines, string& fault) {
    view::Navigator& in = bench.navigator();
    Value cell, uses;
    if (!read_answer(in.children(path, 0), cell, fault) ||
        !read_answer(in.uses(number_of(cell["definition"]), first - 1 + kMost), uses, fault)) {
        return false;
    }
    const std::uint64_t all = number_of(uses["total"]), copies = number_of(uses["copies"]);
    const std::vector<Value>& rows = uses["rows"].elements();
    const string what = text_of(cell["cell"]) + " is a cell (" + bench.place_of(cell) + ")";
    if (!starts_in(first, all, fault)) return false;
    if (all == 0) {
        lines.add(what + ". Nothing uses it.");
        return true;
    }
    lines.add(what + ", with " + count(copies, "copy", "copies") +
              " in the circuit. It stands in " + count(all, "place") + " of the netlist" +
              part_text(first, rows.size() - (first - 1), all) + ":");
    for (size_t k = first - 1; k < rows.size(); ++k) {
        const string above = text_of(rows[k]["cell"]);
        const std::uint64_t each = number_of(rows[k]["copies"]);
        lines.add(path_of(text_of(rows[k]["path"]), text_of(rows[k]["name"])) + ", " +
                  (above.empty() ? "at the top level" : "in cell " + above) +
                  (each > 1 ? ", " + count(each, "copy", "copies") : ""));
    }
    lines.add(rest_text(rows.size(), all));
    return true;
}

// The lines that call a cell which the netlist does not have
bool calls_of_missing(Bench& bench, const string& name, Lines& lines) {
    const query::Session& session = bench.netlist().session();
    if (session.unbound_lines(ascii_lower(name)).empty()) return false;
    query::Paged<query::InstanceRef> calls;
    query::QueryError error;
    query::Page page;
    page.limit = kMost;
    if (!query::instances_of(session, name, page, calls, error) || calls.total == 0) return false;
    lines.add("The netlist does not have the cell " + name + ". " + count(calls.total, "line") +
              (calls.total == 1 ? " calls it:" : " call it:"));
    const view::NameReader reader(bench.navigator());
    for (const query::InstanceRef& call : calls.items) {
        string above;
        const bool is_in_cell = reader.read_cell(call.parent, above);
        lines.add(path_of(above, call.instance) + ", " +
                  (is_in_cell ? "in cell " + call.parent : "at the top level") + " (" +
                  bench.place(call.loc.file, call.loc.line) + ")" +
                  (call.has_copies && call.copies > 1 ? ", " + count(call.copies, "copy", "copies")
                                                      : ""));
    }
    if (calls.total > calls.items.size()) {
        lines.add("… and " + whole(calls.total - calls.items.size()) + " more");
    }
    return true;
}

string row_text(const Value& row) {
    const string kind = text_of(row["kind"]), name = text_of(row["name"]),
                 path = text_of(row["path"]), cell = text_of(row["cell"]), of = text_of(row["of"]);
    const std::uint64_t copies = number_of(row["copies"]);
    if (kind == "cell") {
        return "cell " + name + ", first at " + path + ", " + count(copies, "copy", "copies");
    }
    return path_of(path, name) + " " + kind + (of.empty() ? "" : " " + of) +
           (cell.empty() ? "" : ", in cell " + cell) +
           (copies > 1 ? ", " + count(copies, "copy", "copies") : "");
}

} // namespace

bool find(Bench& bench, const Given& given, string& text) {
    const string& part = *given.text("text");
    const size_t first = given.number("first", 1);
    Value found;
    if (!read_answer(bench.navigator().find(part, first - 1 + kMost, bench.level()), found, text)) {
        return false;
    }
    const std::uint64_t all = number_of(found["total"]);
    const std::vector<Value>& rows = found["rows"].elements();
    Lines lines;
    const auto cell = std::find_if(rows.begin(), rows.end(), [&](const Value& row) {
        return text_of(row["kind"]) == "cell" &&
               equals_ignore_case(text_of(row["name"]), trim(part));
    });
    const bool has_cell = cell != rows.end();
    if (has_cell && !uses_of(bench, text_of((*cell)["path"]), first, lines, text)) return false;
    if (has_cell && first > 1) { // (the rest of its places)
        text = lines.text();
        return true;
    }
    const bool is_missing = !has_cell && calls_of_missing(bench, string(trim(part)), lines);
    if (all == 0) {
        string gap;
        const Texts alike = view::NameReader(bench.navigator()).close_to(part, bench.level(), gap);
        text = is_missing ? lines.text()
                          : "Nothing has a name like " + part + (gap.empty() ? "" : ": " + gap) +
                                (alike.empty() ? "" : ". Similar names: " + joined(alike)) +
                                ". A part of a name is enough, and * and ? stand for any letters.";
        return true;
    }
    if (!starts_in(first, all, text)) return false;
    Texts others;
    for (size_t k = first - 1; k < rows.size(); ++k) {
        if (others.size() == (has_cell ? kMostBesides : kMost)) break;
        if (!has_cell || &rows[k] != &*cell) others.push_back(row_text(rows[k]));
    }
    const std::uint64_t left = all - has_cell;
    if (!others.empty()) {
        lines.add((has_cell || is_missing ? "\n" + whole(left) + " others have it in their name"
                                          : whole(left) + " found") +
                  part_text(first, others.size(), left) +
                  ". Of a cell that is used often only one copy is listed:");
        lines.add(others);
        // (the whole name of a cell has its own list: there a part of the name finds the others)
        if (!has_cell) lines.add(rest_text(first - 1 + others.size(), left));
    }
    text = lines.text();
    return true;
}

} // namespace spice::agent
