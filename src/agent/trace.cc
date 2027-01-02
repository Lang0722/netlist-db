// `circuit_trace`: the way of a signal through gates, registers and blocks: back to what decides a
// net, forward to what follows it, or from one net to another.
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "agent/answers.h"
#include "agent/lines.h"
#include "agent/rows.h"
#include "query/trace_signal.h"

namespace spice::agent {

using std::size_t;
using std::string;
using std::string_view;

namespace {

constexpr size_t kMost = 100;    // rows in one answer
constexpr size_t kMostFrom = 16; // nets that a step follows
constexpr size_t kMostAt = 20;   // places of one kind of end

// `2 n<1> by xinv2 y (inv), inverted, from a=n<0>`: the step, a net, what sets it, and the nets
// that it follows
string step_text(const query::SignalRow& row) {
    string text = std::to_string(row.step) + " " + row.net + " by ";
    if (row.cell.empty()) {
        text += (row.through.empty() ? "devices" : row.through) + " in " + level_name(row.by);
    } else {
        text += row.by + (row.pin.empty() ? "" : " " + row.pin) + " (" + row.cell + ")";
    }
    if (row.is_register) text += ", a register";
    if (!row.holds.empty()) text += " with its state also on " + first_of(row.holds, 6);
    if (row.inverts) text += ", inverted";
    if (const string range = range_text(row.range, row.count); !range.empty()) text += ", " + range;
    Texts from;
    for (const auto& [pin, net] : row.from) from.push_back(pin + "=" + net);
    if (from.empty()) return text;
    return text + ", from " + first_of(from, kMostFrom, " ") +
           (from.size() > kMostFrom ? " (and " + whole(from.size() - kMostFrom) + " more)" : "");
}

// Why a trace does not go on
string end_words(const string& end, bool is_back) {
    if (end == "register") {
        return is_back ? "registers, which keep their state (through_registers goes on behind them)"
                       : "the inputs of registers (through_registers goes on behind them)";
    }
    static constexpr std::pair<string_view, string_view> kWords[] = {
        {"source", "sources"},
        {"port", "ports of the top cell"},
        {"supply", "supplies that it switches or controls"},
        {"undriven", "nets that nothing in the netlist drives: inputs, or a wrong name"},
        {"constant", "nets that only supplies decide"},
        {"inside", "pins of cells of which no other pin follows it"},
        {"unread", "nets that nothing reads"},
        {"unknown", "cells that the netlist does not have"},
        {"depth", "not followed further (depth)"}};
    for (const auto& [name, words] : kWords) {
        if (end == name) return string(words);
    }
    return end;
}

Texts end_lines(const std::vector<query::SignalEnds>& ends, bool is_back) {
    Texts lines;
    if (!ends.empty()) lines.emplace_back("It ends at:");
    for (const query::SignalEnds& end : ends) {
        lines.push_back("  " + end_words(end.end, is_back) + " (" + whole(end.count) +
                        "): " + first_of(end.at, kMostAt));
    }
    return lines;
}

string title_of(const query::SignalTraceInfo& found) {
    const string steps = count(found.all_steps, "step");
    if (found.direction == "path") {
        return "The way from " + found.net + " to " + found.to + ", " + steps +
               (!found.has_sense ? ""
                : found.inverts  ? "; " + found.to + " goes down when " + found.net + " goes up"
                                 : "; " + found.to + " goes up when " + found.net + " goes up");
    }
    return (found.direction == "back" ? "What decides " + found.net + ", "
                                      : "What follows " + found.net + ", ") +
           steps;
}

// The name of a net from the root of the session of `path`, as the level `near` knows it
bool name_from_root(Bench& bench, const string& name, const string& near, const string& path,
                    string& whole_name, string& fault) {
    view::Named found;
    if (!bench.find_net(name, near, found, fault)) return false;
    string level;
    if (!bench.navigator().have_one_root(path, found.at, level)) {
        fault = name + " is in another top cell than " + path + ".";
        return false;
    }
    whole_name = path_of(level, found.name);
    return true;
}

} // namespace

bool trace(Bench& bench, const Given& given, string& text) {
    const string &name = *given.text("net"), *to = given.text("to"),
                 *direction = given.text("direction"), *path = given.text("path");
    query::SignalTraceOptions options;
    query::QueryError error;
    if (direction != nullptr && !direction->empty() &&
        !query::read_signal_dir(*direction, options.direction, error)) {
        text = "direction is back, to what decides the net, or forward, to what follows it.";
        return false;
    }
    string near;
    if (!bench.find_level(path, near, text)) return false;
    // A full name is one of the whole circuit: there the level that is open does not count
    view::Named net;
    if (!bench.find_net(name, near, net, text)) return false;
    const bool is_here = path != nullptr || name.find_first_of("./") == string::npos;
    const string level = is_here ? near : net.at;
    string scope, from, until;
    const query::Session& session = bench.navigator().signals_at(level, scope);
    if (!name_from_root(bench, name, near, level, from, text)) return false;
    if (to != nullptr && !to->empty() && !name_from_root(bench, *to, near, level, until, text)) {
        return false;
    }
    options.to = until;
    options.has_depth = given.has("depth");
    options.depth =
        static_cast<std::uint32_t>(std::min<std::uint64_t>(given.number("depth", 20), 100000));
    options.through_registers = given.yes("through_registers");
    const size_t first = given.number("first", 1);
    query::Page page;
    page.limit = kMost;
    page.has_cursor = true;
    page.cursor = std::to_string(first - 1);
    query::SignalTraceInfo found;
    if (!query::trace_signal(session, is_here ? scope : "", from, options, page, found, error)) {
        text = tool_text(error.message);
        return false;
    }
    if (!starts_in(first, found.steps.total, text)) return false;
    Lines lines;
    if (found.direction == "path" && !found.is_found) {
        lines.add("There is no way from " + found.net + " to " + found.to +
                  " for a signal, in neither direction" +
                  (options.through_registers
                       ? "."
                       : " without going through a register (through_registers goes on behind "
                         "them)."));
    } else {
        Texts rows;
        for (const query::SignalRow& row : found.steps.items) rows.push_back(step_text(row));
        rows.resize(rows.empty() ? 0 : fitting(rows));
        lines.add(title_of(found) +
                  (rows.size() < found.steps.total
                       ? "; here are the rows " + whole(first) + " to " +
                             whole(first + rows.size() - 1) + " of " + whole(found.steps.total)
                       : "") +
                  (rows.empty() ? "." : ":"));
        lines.add(rows);
    }
    lines.add(end_lines(found.ends, found.direction == "back"));
    if (!found.supplies.empty()) {
        lines.add("Supplies of what is on the way: " + first_of(found.supplies, 20));
    }
    if (found.truncated) {
        lines.add(
            "It was not followed to its end: there are too many steps. Ask with a smaller "
            "depth, or from a net that is further on.");
    }
    // (the title has the full name)
    std::vector<string> caveats;
    for (string& one : found.caveats) {
        if (one.find("read as a full name from the root") == string::npos) {
            caveats.push_back(std::move(one));
        }
    }
    text = lines.add(notes_of(caveats)).text();
    return true;
}

} // namespace spice::agent
