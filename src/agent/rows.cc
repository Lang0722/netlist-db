#include "agent/rows.h"

#include <algorithm>
#include <utility>

#include "query/device_row.h"
#include "query/level_info.h"

namespace spice::agent {

using std::size_t;
using std::string;
using std::string_view;

namespace {

constexpr size_t kMostPins = 24;                 // of one direction that a row tells
constexpr size_t kFewNames = 16, kFewLines = 12; // that are told one by one
constexpr size_t kFewestAlike = 8; // lines that become one: numbers of fewer are alike by chance

string value_text(const query::DeviceValue& value) {
    if (!value.is_number) return value.text;
    if (value.list.size() < 2) return si(value.number);
    Texts numbers;
    for (const double x : value.list) numbers.push_back(si(x));
    return "(" + joined(numbers, " ") + ")";
}

} // namespace

Texts with_buses(const std::vector<query::NamePair>& names) {
    Texts texts;
    for (const auto& [name, rest] :
         names.size() > kFewNames ? query::pair_patterns(names) : names) {
        texts.push_back(name + rest);
    }
    return texts;
}

Texts with_rows(const Texts& lines) {
    if (lines.size() <= kFewLines) return lines;
    std::vector<query::PatternRow> rows;
    for (const string& line : lines) rows.push_back({{line}, 0});
    Texts texts;
    for (const query::Pattern& row : query::patterns_of(rows, kFewestAlike)) {
        const string range = range_text(row.range, row.count);
        texts.push_back(row.texts[0] + (range.empty() ? "" : " " + range));
    }
    return texts;
}

string range_text(const string& range, size_t count) {
    if (count < 2) return "";
    return (range.empty() ? "" : "for " + range + " ") + "(" + whole(count) + " of them)";
}

string pins_text(const std::vector<query::PinGroup>& groups) {
    Texts all;
    for (const query::PinGroup& group : groups) {
        Texts pins;
        for (const auto& [pin, net] : group.pins) pins.push_back(pin + "=" + net);
        const string what = group.role == "pins" ? "" : group.role + " ";
        all.push_back(
            what + first_of(pins, kMostPins, " ") +
            (pins.size() > kMostPins ? " (and " + whole(pins.size() - kMostPins) + " more)" : ""));
    }
    return joined(all, "; ");
}

string row_text(const query::LevelLine& row) {
    Texts words = {row.name, row.model.empty() ? row.kind : row.model};
    for (const query::DeviceValue& value : row.params) {
        words.push_back(value.name + "=" + value_text(value));
    }
    words.push_back(range_text(row.range, row.count));
    const string pins = pins_text(row.pins);
    string text;
    for (const string& word : words) {
        if (!word.empty()) text += (text.empty() ? "" : " ") + word;
    }
    return text + (pins.empty() ? "" : ": " + pins);
}

string in_tool_words(string text) {
    static constexpr std::pair<string_view, string_view> kTools[] = {
        // (circuit_values tells the card with the value)
        {", which this query does not read (resolve_model gives the card's parameters)", ""},
        {" (resolve_model gives the card's parameters)", ""},
        {"resolve_param on", "circuit_values of"},
        {"query `diagnostics`", "circuit_checks"},
        {"query `summary`", "circuit_overview"},
        {"`diagnostics`", "circuit_checks"},
        {"`summary`", "circuit_overview"},
        {"`devices`", "circuit_devices"},
        {"`params`", "the values"},
        {"net_summary", "circuit_net"},
        {"net_info", "circuit_net"},
        {"level_info", "circuit_level"},
        {"element_info", "circuit_level"},
        {"subckt_info", "circuit_level"},
        {"trace_signal", "circuit_trace"},
        {"list_subckts", "circuit_overview"}};
    for (const auto& [name, tool] : kTools) {
        for (size_t at = 0; (at = text.find(name, at)) != string::npos; at += tool.size()) {
            text.replace(at, name.size(), tool);
        }
    }
    text.erase(std::remove(text.begin(), text.end(), '`'), text.end());
    return text;
}

string tool_text(const string& text) {
    const bool is_name = !text.empty() && text[0] == '`'; // (at its beginning)
    string told = in_tool_words(text);
    return is_name ? told : sentence(std::move(told));
}

Texts notes_of(const std::vector<string>& caveats) {
    Texts notes;
    for (const string& note : caveats) notes.push_back("(" + tool_text(note) + ".)");
    return notes;
}

bool level_rows(Bench& bench, const string& path, size_t first, size_t most, LevelRows& rows,
                string& fault) {
    string rest;
    const query::Session& session = bench.navigator().signals_at(path, rest);
    query::LevelInfo level;
    query::QueryError error;
    query::Page page;
    page.limit = most;
    page.has_cursor = true;
    page.cursor = std::to_string(first - 1);
    if (!query::level_info(session, rest, page, level, error)) {
        fault = error.message;
        return false;
    }
    for (const query::LevelLine& row : level.lines.items) rows.rows.push_back(row_text(row));
    rows.total = level.lines.total;
    rows.kinds = std::move(level.kinds);
    rows.wires = level.wire_resistors + level.wire_capacitors;
    // (circuit_checks tells what is wrong, and the values are on the lines)
    const std::vector<string> of_values = query::value_caveats(session.circuit());
    std::vector<string> caveats;
    for (string& one : level.caveats) {
        if (std::find(of_values.begin(), of_values.end(), one) == of_values.end()) {
            caveats.push_back(std::move(one));
        }
    }
    rows.notes = notes_of(caveats);
    return true;
}

string kinds_text(const std::vector<query::LevelKind>& kinds, size_t most) {
    Texts all;
    for (const query::LevelKind& one : kinds) {
        all.push_back(whole(one.count) + " " + (one.model.empty() ? one.kind : one.model));
    }
    return first_of(all, most);
}

} // namespace spice::agent
