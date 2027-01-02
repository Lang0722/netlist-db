// The helpers of the tests about signals: cells of a few transistors, and the rows of the answers
// as short texts.
#pragma once

#include <gtest/gtest.h>

#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "query_kit.h"

namespace signal_kit {

using namespace query_kit;

// Gates between the global net `vdd` and the ground: an inverter, NAND and NOR of two inputs, a
// transmission gate (on while `c` is high), a tristate inverter (on while `e` is high), a latch
// (open while `e` is high), a register of two latches, a cell of a RAM.
inline const char* const kCells = ".global vdd\n"
                                  ".model nch nmos level=1\n"
                                  ".model pch pmos level=1\n"
                                  ".subckt inv a y\n"
                                  "mn y a 0 0 nch w=1u l=0.1u\n"
                                  "mp y a vdd vdd pch w=2u l=0.1u\n"
                                  ".ends\n"
                                  ".subckt nd2 a b y\n"
                                  "mn1 y a n1 0 nch w=2u l=0.1u\n"
                                  "mn2 n1 b 0 0 nch w=2u l=0.1u\n"
                                  "mp1 y a vdd vdd pch w=2u l=0.1u\n"
                                  "mp2 y b vdd vdd pch w=2u l=0.1u\n"
                                  ".ends\n"
                                  ".subckt nr2 a b y\n"
                                  "mn1 y a 0 0 nch w=1u l=0.1u\n"
                                  "mn2 y b 0 0 nch w=1u l=0.1u\n"
                                  "mp1 y a p1 vdd pch w=4u l=0.1u\n"
                                  "mp2 p1 b vdd vdd pch w=4u l=0.1u\n"
                                  ".ends\n"
                                  ".subckt tg a y c cn\n"
                                  "mn y c a 0 nch w=1u l=0.1u\n"
                                  "mp y cn a vdd pch w=2u l=0.1u\n"
                                  ".ends\n"
                                  ".subckt tinv a y e en\n"
                                  "mn1 y e n1 0 nch w=2u l=0.1u\n"
                                  "mn2 n1 a 0 0 nch w=2u l=0.1u\n"
                                  "mp1 y en p1 vdd pch w=4u l=0.1u\n"
                                  "mp2 p1 a vdd vdd pch w=4u l=0.1u\n"
                                  ".ends\n"
                                  ".subckt lat d e q\n"
                                  "xe e en inv\n"
                                  "xt d m e en tg\n"
                                  "x1 m mb inv\n"
                                  "xk mb m en e tinv\n"
                                  "x2 mb q inv\n"
                                  ".ends\n"
                                  ".subckt ff d ck q\n"
                                  "xc ck cn inv\n"
                                  "xm d cn m lat\n"
                                  "xs m ck q lat\n"
                                  ".ends\n"
                                  ".subckt bit bl blb wl\n"
                                  "mn1 t c 0 0 nch w=2u l=0.1u\n"
                                  "mp1 t c vdd vdd pch w=1u l=0.1u\n"
                                  "mn2 c t 0 0 nch w=2u l=0.1u\n"
                                  "mp2 c t vdd vdd pch w=1u l=0.1u\n"
                                  "ma1 bl wl t 0 nch w=1u l=0.1u\n"
                                  "ma2 blb wl c 0 nch w=1u l=0.1u\n"
                                  ".ends\n"
                                  "vdd vdd 0 1\n";

// Loads the lines of a top level, with the cells above them
inline Net load_lines(const TempFolder& folder, const std::string& name, const std::string& lines) {
    return load_text(folder, name, "* " + name + "\n" + kCells + lines);
}

// The chip of tests/decks/signals.sp: two rows of registers, a RAM, a regulator
inline Net load_chip() { return load(repo("tests/decks/signals.sp")); }

using Texts = std::vector<std::string>;

inline std::string text_of(const std::vector<std::pair<std::string, std::string>>& pins) {
    std::string text;
    for (const auto& [pin, net] : pins) text += (text.empty() ? "" : ", ") + pin + "=" + net;
    return text;
}

// `2 y < x1 inv.y(a=n1) inverts`, `3 q{i} < x1 pass transistor(m1.d=a{i}) for i=0..3`
inline std::string text_of(const SignalRow& row) {
    std::string text = std::to_string(row.step) + " " + row.net + " <";
    if (!row.by.empty()) text += " " + row.by;
    text += " " + (row.cell.empty() ? row.through : row.cell + "." + row.pin);
    text += "(" + text_of(row.from) + ")";
    if (row.inverts) text += " inverts";
    if (row.is_register) text += " register";
    if (!row.holds.empty()) text += " holds " + joined(row.holds, ", ");
    if (!row.range.empty()) text += " for " + row.range;
    return text;
}

// `register 4: x{0..3}.q`
inline std::string text_of(const SignalEnds& ends) {
    return ends.end + " " + std::to_string(ends.count) + ": " + joined(ends.at, ", ");
}

// `in a=n1, b=n2; out y=n3`
inline std::string text_of(const std::vector<PinGroup>& groups) {
    std::string text;
    for (const PinGroup& group : groups) {
        text += (text.empty() ? "" : "; ") + group.role + " " + text_of(group.pins);
    }
    return text;
}

// `x{i} inv: in a=a{i}; out y=y{i} for i=0..3`, `m1 mosfet nch: pins d=y, g=a, s=0, b=0`
inline std::string text_of(const LevelLine& line) {
    std::string text = line.name;
    for (const std::string& part : {line.kind, line.model}) {
        if (!part.empty()) text += " " + part;
    }
    text += ": " + text_of(line.pins);
    return line.range.empty() ? text : text + " for " + line.range;
}

// `mosfet nch g 4`, `inv a 2`
inline std::string text_of(const NetPins& pins) {
    std::string text;
    for (const std::string& part : {pins.kind, pins.model, pins.pin}) {
        if (!part.empty()) text += part + " ";
    }
    return text + std::to_string(pins.count) + (pins.drives ? " drives" : "");
}

// `xl{i} lane vdd 84 for i=0..1`: the pins are those of each one
inline std::string text_of(const NetPart& part) {
    std::string text = part.name;
    for (const std::string& word : {part.kind, part.model, part.pin}) {
        if (!word.empty()) text += " " + word;
    }
    text += " " + std::to_string(part.pins);
    return part.range.empty() ? text : text + " for " + part.range;
}

template <class T>
Texts texts_of(const std::vector<T>& items) {
    Texts texts;
    for (const T& item : items) texts.push_back(text_of(item));
    return texts;
}

// The ports of each instance of the top level by what they do, by the name of the instance
inline std::map<std::string, std::string> roles(const Net& net) {
    std::map<std::string, std::string> texts;
    for (const LevelLine& line : net.level_info("", all_page()).get().lines.items) {
        if (line.kind.empty()) texts[line.name] = text_of(line.pins);
    }
    return texts;
}

inline SignalTraceOptions forward() {
    SignalTraceOptions options;
    options.direction = SignalDir::Forward;
    return options;
}
inline SignalTraceOptions way_to(std::string_view net) {
    SignalTraceOptions options;
    options.to = net;
    return options;
}

inline SignalTraceInfo back(const Net& net, std::string_view scope, std::string_view name) {
    return net.trace_signal(scope, name, {}, all_page()).get();
}
inline SignalTraceInfo ahead(const Net& net, std::string_view scope, std::string_view name) {
    return net.trace_signal(scope, name, forward(), all_page()).get();
}
inline Texts steps(const SignalTraceInfo& trace) { return texts_of(trace.steps.items); }
inline Texts ends(const SignalTraceInfo& trace) { return texts_of(trace.ends); }

} // namespace signal_kit
