// `circuit_net`: what is on a net, through all levels. Of a small one each pin, and of a large one
// (a supply, a clock) how much of what, and where.
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "agent/answers.h"
#include "agent/lines.h"
#include "agent/rows.h"
#include "dspf/files.h"
#include "query/net_info.h"
#include "query/net_summary.h"

namespace spice::agent {

using std::size_t;
using std::string;

namespace {

constexpr size_t kMostPins = 40; // of a net that is told pin by pin
constexpr size_t kFewPins = 12;  // of one kind, on a net with more than that
constexpr size_t kMostRows = 15; // models, cells
constexpr size_t kMostParts = 40;
constexpr size_t kMostPieces = 20; // of a level of an extraction
constexpr size_t kMostWires = 3;   // levels where a DSPF tells of the wires

struct Kind {
    const char* key;
    const char* words;
};
constexpr Kind kKinds[] = {{"drives", "drains, sources, supplies"},
                           {"gates", "gates"},
                           {"passives", "resistors, capacitors and others"},
                           {"bulks", "bulks"},
                           {"unknowns", "pins of cells that are not in the netlist"}};

// `XLDO.MPASS g`
string pin_name(const Value& pin) {
    return path_of(text_of(pin["path"]), text_of(pin["name"])) + " " + text_of(pin["pin"]);
}

// The pins of one kind, each with its device: sizes, and the other nets
Texts pin_lines(Bench& bench, const std::vector<Value>& pins, std::vector<Value>& devices) {
    Texts lines;
    for (const Value& pin : pins) {
        Value answer;
        string fault;
        const bool is_there = read_answer(
            bench.navigator().element(text_of(pin["path"]), text_of(pin["name"])), answer, fault);
        const Value& device = answer["element"];
        lines.push_back("  " + pin_name(pin) + ": " +
                        (is_there ? about(device) : text_of(pin["kind"])));
        if (is_there) devices.push_back(device);
    }
    return lines;
}

string names_of(const std::vector<Value>& pins, std::uint64_t all) {
    Texts names;
    for (const Value& pin : pins) {
        names.push_back(pin_name(pin) + " (" + text_of(pin["kind"]) + ")");
    }
    return joined(names) +
           (all > pins.size() ? " … and " + whole(all - pins.size()) + " more" : "");
}

// `31,639 nch_svt g, as X1.M4`
Texts rows_of(const std::vector<query::NetPins>& all) {
    Texts lines;
    for (const query::NetPins& one : all) {
        if (lines.size() == kMostRows) {
            lines.push_back("  … and " + whole(all.size() - kMostRows) + " more");
            break;
        }
        lines.push_back("  " + whole(one.count) + " " + (one.model.empty() ? one.kind : one.model) +
                        " " + one.pin + (one.drives ? " (this pin drives it)" : "") +
                        (one.count == 1 ? ": " : ", as ") + one.first);
    }
    return lines;
}

// A net with many pins: how much of what, and where
bool read_summary(Bench& bench, const string& home, const string& name, size_t first,
                  query::NetSummary& net, string& fault) {
    string scope;
    const query::Session& session = bench.navigator().signals_at(home, scope);
    query::QueryError error;
    query::Page page;
    page.limit = kMostParts;
    page.has_cursor = true;
    page.cursor = std::to_string(first - 1);
    if (!query::net_summary(session, scope, name, page, net, error, true)) {
        fault = error.message;
        return false;
    }
    return starts_in(first, net.parts.total, fault);
}

void add_summary(const query::NetSummary& net, size_t first, Lines& lines) {
    lines.add("By model and pin:").add(rows_of(net.devices));
    if (!net.cells.empty()) lines.add("On gates, registers and other small cells:");
    lines.add(rows_of(net.cells));
    if (!net.names.empty()) {
        lines.add(
            "Wires join it with: " + first_of(net.names, 20) +
            (net.wires > 0 ? " (" + count(net.wires, "resistor") + " of an extraction)" : ""));
    }
    lines.add("What has the most pins on it in " + level_name(net.level) +
              part_text(first, net.parts.items.size(), net.parts.total) + ":");
    for (const query::NetPart& part : net.parts.items) {
        const string range = range_text(part.range, part.count);
        lines.add("  " + part.name + " " + (part.model.empty() ? part.kind : part.model) +
                  (part.pin.empty() ? "" : " " + part.pin) + (range.empty() ? "" : " " + range) +
                  ": " + count(part.pins, "pin") + (part.count > 1 ? " each" : ""));
    }
    lines.add(
        "(Ask with one of these as path for what is in it. circuit_devices with net=NAME "
        "lists the devices on a net, with their sizes; circuit_trace follows a signal.)");
    lines.add(notes_of(net.caveats));
}

// Where an extraction has cut the net into pieces, and how much its wires are. (Those of a DSPF are
// not in memory: in_dspf)
Texts wires_of(const Value& one) {
    Texts lines;
    const std::vector<Value>& cuts = one["cuts"].elements();
    for (const Value& cut : cuts) {
        Texts pieces = {text_of(cut["net"])};
        for (const Value& piece : cut["pieces"].elements()) pieces.push_back(text_of(piece));
        const string path = text_of(cut["path"]);
        lines.push_back("Pieces that the wires of an extraction join" +
                        (path.empty() ? "" : ", in " + path) + ": " +
                        first_of(pieces, kMostPieces));
    }
    const std::uint64_t all = number_of(one["cutCount"]);
    if (all > cuts.size()) {
        lines.push_back("… and so in " + count(all - cuts.size(), "level") + " more");
    }
    const Value& wires = one["wires"];
    const std::uint64_t resistors = number_of(wires["resistors"]),
                        capacitors = number_of(wires["capacitors"]);
    Texts parts;
    if (resistors > 0) parts.push_back(count(resistors, "resistor"));
    if (capacitors > 0) {
        parts.push_back(count(capacitors, "capacitor") + " with " +
                        si(real_of(wires["farads"]), 4) + "F together");
    }
    if (!parts.empty()) lines.push_back("Its wires: " + joined(parts));
    return lines;
}

// The levels where the net has pins or pieces, each with the name of the net there
std::vector<std::pair<string, string>> levels_of(const Value& one) {
    std::vector<std::pair<string, string>> levels;
    const auto add = [&](const Value& path, const Value& net) {
        std::pair<string, string> level(text_of(path), text_of(net));
        if (std::find(levels.begin(), levels.end(), level) == levels.end()) {
            levels.push_back(std::move(level));
        }
    };
    for (const Value& cut : one["cuts"].elements()) add(cut["path"], cut["net"]);
    add(one["home"], one["name"]);
    for (const Kind& kind : kKinds) {
        for (const Value& pin : one["ends"][kind.key].elements()) add(pin["path"], pin["net"]);
    }
    return levels;
}

// What a DSPF tells of the wires of the net
Texts in_dspf(Bench& bench, const Value& one) {
    Texts lines;
    for (const auto& [path, name] : levels_of(one)) {
        string scope;
        const query::Session& session = bench.navigator().signals_at(path, scope);
        const bool is_extracted = session.with_dspf([](dspf::DspfFiles& files) {
            return !files.included_files().empty() || !files.back_annotated().empty();
        });
        if (!is_extracted) return lines;
        query::NetInfo net;
        query::QueryError error;
        query::Page page;
        page.limit = 1;
        if (!query::net_info(session, scope, name, query::NetView::Logical, page, net, error) ||
            !net.has_parasitics) {
            continue;
        }
        const query::Parasitics& all = net.parasitics;
        Texts words;
        if (all.has_total_cap) words.push_back("total capacitance " + si(all.total_cap, 4) + "F");
        words.push_back(count(all.r_count, "resistor") +
                        (all.has_r_sum ? " with " + si(all.r_sum, 4) + " Ohm together" : ""));
        words.push_back(count(all.c_count, "capacitor") +
                        (all.has_c_sum ? " with " + si(all.c_sum, 4) + "F together" : ""));
        const string &own = all.from_other_level ? all.dspf_net : net.net,
                     &level = all.from_other_level ? all.dspf_scope : path;
        const string line = "Its wires in " + bench.file_name(all.file) + ", as " + own +
                            (level.empty() ? "" : " of " + level) + ": " + joined(words);
        if (std::find(lines.begin(), lines.end(), line) == lines.end()) lines.push_back(line);
        if (lines.size() == kMostWires) break;
    }
    return lines;
}

} // namespace

bool net(Bench& bench, const Given& given, string& text) {
    const string& name = *given.text("net");
    string near;
    view::Named found;
    if (!bench.find_level(given.text("path"), near, text) ||
        !bench.find_net(name, near, found, text)) {
        return false;
    }
    // Of a net with the wires of an extraction, what is on all its pieces
    Value one;
    string fault;
    const bool has_wires =
        read_answer(bench.navigator().whole_net(found.at, found.name, kMostPins), one, fault) &&
        one.has("wires");
    Value piece; // (that has the name)
    const bool is_piece =
        read_answer(bench.navigator().net(found.at, found.name, kMostPins), piece, text);
    if (!has_wires) {
        if (!is_piece) return false;
        one = piece;
    }
    std::uint64_t all = 0;
    size_t told = 0;
    for (const Kind& kind : kKinds) {
        all += number_of(one["counts"][kind.key]);
        told += one["ends"][kind.key].elements().size();
    }
    const bool is_few = all == told && all <= kMostPins && !is_yes(one["isMore"]);
    const string kind = text_of(one["kind"]), home = text_of(one["home"]),
                 own = text_of(one["name"]);
    const size_t first = given.number("first", 1);
    query::NetSummary summary;
    if (!is_few) {
        if (!read_summary(bench, home, own, first, summary, text)) return false;
        if (has_wires) all = summary.pins;
    }
    const bool is_everywhere = kind == "ground" || kind == "global";
    Lines lines;
    std::vector<Value> devices;
    lines.add((is_everywhere ? own : path_of(home, own)) +
              in_brackets({kind == "net" ? "" : kind}) +
              (is_everywhere && !home.empty() ? " of " + home : "") + // (one of some top cells)
              ", " +
              (is_few ? "all that is on it" : count(all, "pin")) + " in all levels" +
              (!has_wires ? ""
               : is_few   ? ", but for the wires of an extraction"
                          : ", with the capacitors of the wires of an extraction") +
              ":");
    Texts others; // (too many of them)
    for (const Kind& each : kKinds) {
        const std::vector<Value>& pins = one["ends"][each.key].elements();
        const std::uint64_t n = number_of(one["counts"][each.key]);
        const string words = sentence(each.words) + " (" + whole(n) + "):";
        if (n == 0 || (has_wires && !is_few)) continue;
        if (each.key == string("bulks") && (is_few || n <= kFewPins)) {
            lines.add(words + " " + names_of(pins, n)); // (their sources are above, most often)
        } else if (is_few || n <= kFewPins) {
            lines.add(words).add(pin_lines(bench, pins, devices));
        } else {
            others.push_back(whole(n) + " " + each.words);
        }
    }
    if (all == 0) lines.add("Nothing is on it.");
    if (!others.empty()) lines.add("Not one by one: " + joined(others, "; ") + ".");
    if (!is_few) add_summary(summary, first, lines);
    Elements told_of(bench, "");
    told_of.add(devices);
    lines.add(told_of.left_out(0, told_of.size()));
    if (has_wires && is_few) lines.add(wires_of(one));
    lines.add(in_dspf(bench, one));
    if (is_piece && piece.has("volts")) {
        const string shown = text_of(piece["name"]);
        lines.add("Voltage " + (has_wires && shown != own ? "of " + shown + " " : "") +
                  "in the operating point: " + si(real_of(piece["volts"]), 5));
    }
    text = lines.text();
    return true;
}

} // namespace spice::agent
