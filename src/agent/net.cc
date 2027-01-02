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
bool summary_of(Bench& bench, const string& home, const string& name, size_t first, Lines& lines,
                string& fault) {
    string scope;
    const query::Session& session = bench.navigator().signals_at(home, scope);
    query::NetSummary net;
    query::QueryError error;
    query::Page page;
    page.limit = kMostParts;
    page.has_cursor = true;
    page.cursor = std::to_string(first - 1);
    if (!query::net_summary(session, scope, name, page, net, error)) {
        fault = error.message;
        return false;
    }
    if (!starts_in(first, net.parts.total, fault)) return false;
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
    return true;
}

// What an extraction has measured of its wires (DSPF)
string parasitics_of(Bench& bench, const string& home, const string& name) {
    string scope;
    const query::Session& session = bench.navigator().signals_at(home, scope);
    const bool is_extracted = session.with_dspf([](dspf::DspfFiles& files) {
        return !files.included_files().empty() || !files.back_annotated().empty();
    });
    if (!is_extracted) return "";
    query::NetInfo net;
    query::QueryError error;
    query::Page page;
    page.limit = 1;
    if (!query::net_info(session, scope, name, query::NetView::Logical, page, net, error) ||
        !net.has_parasitics) {
        return "";
    }
    const query::Parasitics& all = net.parasitics;
    Texts words;
    if (all.has_total_cap) words.push_back("total capacitance " + si(all.total_cap, 4) + "F");
    words.push_back(count(all.r_count, "resistor") +
                    (all.has_r_sum ? " with " + si(all.r_sum, 4) + " Ohm together" : ""));
    words.push_back(count(all.c_count, "capacitor") +
                    (all.has_c_sum ? " with " + si(all.c_sum, 4) + "F together" : ""));
    return "Its wires in " + bench.file_name(all.file) + ": " + joined(words) +
           (all.from_other_level ? " (of " + path_of(all.dspf_scope, all.dspf_net) + ")" : "");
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
    Value one;
    if (!read_answer(bench.navigator().net(found.at, found.name, kMostPins), one, text)) {
        return false;
    }
    std::uint64_t all = 0;
    size_t told = 0;
    for (const Kind& kind : kKinds) {
        all += number_of(one["counts"][kind.key]);
        told += one["ends"][kind.key].elements().size();
    }
    const bool is_few = all == told && all <= kMostPins;
    const string kind = text_of(one["kind"]), home = text_of(one["home"]),
                 own = text_of(one["name"]);
    const bool is_everywhere = kind == "ground" || kind == "global";
    Lines lines;
    std::vector<Value> devices;
    lines.add((is_everywhere ? own : path_of(home, own)) +
              in_brackets({kind == "net" ? "" : kind}) + ", " +
              (is_few ? "all that is on it" : count(all, "pin")) + " in all levels:");
    Texts others; // (too many of them)
    for (const Kind& each : kKinds) {
        const std::vector<Value>& pins = one["ends"][each.key].elements();
        const std::uint64_t n = number_of(one["counts"][each.key]);
        const string words = sentence(each.words) + " (" + whole(n) + "):";
        if (n == 0) continue;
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
    if (!is_few && !summary_of(bench, home, own, given.number("first", 1), lines, text)) {
        return false;
    }
    Elements told_of(bench, "");
    told_of.add(devices);
    lines.add(told_of.left_out(0, told_of.size())).add(parasitics_of(bench, home, own));
    if (one.has("volts")) {
        lines.add("Voltage in the operating point: " + si(real_of(one["volts"]), 5));
    }
    text = lines.text();
    return true;
}

} // namespace spice::agent
