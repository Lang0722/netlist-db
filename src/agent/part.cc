#include "agent/part.h"

#include <algorithm>
#include <set>
#include <string_view>

#include "agent/lines.h"
#include "agent/rows.h"
#include "spice/netlist.h"
#include "text/chars.h"

namespace spice::agent {

using std::size_t;
using std::string;

namespace {

constexpr size_t kMostNames = 8; // of the other elements on a net
constexpr size_t kMostNets = 60; // of one kind
constexpr size_t kFew = 40;      // elements that are told with each message

// The answer to `around`: the elements, and the nets on them
bool ask(Bench& bench, const string& path, const Selection& of, Value& answer, string& fault) {
    Texts names = of.elements;
    names.emplace_back(); // (the nets come behind an empty name)
    names.insert(names.end(), of.nets.begin(), of.nets.end());
    return read_answer(bench.navigator().around(path, kMostNames, names), answer, fault);
}

string key_of(const string& net) { return is_ground_name(net) ? "0" : ascii_lower(net); }

struct Part {
    Value level, around; // the answers to `children` and `around`
    std::set<string> elements, nets;
    string words;      // `3 elements and 1 net`
    Texts connections; // the nets that are only between them, and those to the rest
    string matches;
};

bool read(Bench& bench, const string& path, const Selection& of, const char* wanted, Part& part,
          string& fault) {
    if (!ask(bench, path, of, part.around, fault) ||
        !read_answer(bench.navigator().children(path, 2000), part.level, fault)) {
        return false;
    }
    std::set<string> ports, asked;
    for (const Value& port : part.level["ports"].elements()) {
        ports.insert(ascii_lower(text_of(port[0])));
    }
    for (const string& net : of.nets) asked.insert(key_of(net));
    for (const Value& one : part.around["elements"].elements()) {
        part.elements.insert(text_of(one["name"]));
    }
    std::vector<query::NamePair> inside, outside, supplies, chosen; // with what else is on them
    for (const Value& net : part.around["nets"].elements()) {
        const string name = text_of(net["net"]);
        Texts others; // what else is on it
        if (ports.count(ascii_lower(name)) != 0) others.emplace_back("a port of the cell");
        const std::vector<Value>& names = net["names"].elements();
        for (const Value& one : names) others.push_back(text_of(one));
        if (const std::uint64_t n = number_of(net["others"]); n > names.size()) {
            others.push_back(whole(n - names.size()) + " more");
        }
        const string rest = others.empty() ? "" : " (" + joined(others) + ")";
        if (asked.count(ascii_lower(name)) != 0) {
            chosen.emplace_back(name, rest);
            part.nets.insert(name);
        }
        if (number_of(net["mine"]) == 0) continue;
        if (text_of(net["way"]) == "supply") {
            supplies.emplace_back(name, "");
        } else {
            (others.empty() ? inside : outside).emplace_back(name, rest);
        }
    }
    const auto add = [&](const string& words, const std::vector<query::NamePair>& nets) {
        if (nets.empty()) return;
        part.connections.push_back(words + ": " + few_of(with_buses(nets), kMostNets));
    };
    add("Nets only between them", inside);
    add("Nets to the rest of the circuit", outside);
    add("Supplies", supplies);
    add(wanted, chosen);
    part.matches = to_match(part.level["matches"],
                            [&](const string& name) { return part.elements.count(name) != 0; });
    Texts words;
    if (!part.elements.empty()) words.push_back(count(part.elements.size(), "element"));
    if (!of.nets.empty()) words.push_back(count(of.nets.size(), "net"));
    part.words = joined(words, " and ");
    return true;
}

} // namespace

bool split(Bench& bench, const string& path, const Texts& names, Selection& selection,
           string& fault) {
    Value answer;
    if (!ask(bench, path, {names, {}}, answer, fault)) return false;
    std::set<string> missing; // (these are nets)
    for (const Value& one : answer["missing"].elements()) missing.insert(text_of(one));
    for (const string& name : names) {
        (missing.count(name) != 0 ? selection.nets : selection.elements).push_back(name);
    }
    if (!ask(bench, path, selection, answer, fault)) return false;
    const std::vector<Value>& unknown = answer["missing"].elements();
    if (unknown.empty()) return true;
    fault = text_of(unknown.front()) + " is no element and no net of " + level_name(path) +
            ". circuit_find tells where there is one.";
    return false;
}

bool part_text(Bench& bench, const string& path, const Selection& selection, size_t first,
               bool is_of_person, string& text) {
    Part part;
    Value checks;
    if (!read(bench, path, selection,
              is_of_person ? "The nets that are selected" : "The nets that are asked for", part,
              text) ||
        !read_answer(bench.navigator().checks(path), checks, text)) {
        return false;
    }
    const string cell = text_of(part.level["cell"]),
                 place = level_name(path) +
                         (cell.empty() ? ""
                                       : in_brackets({"cell " + cell, bench.place_of(part.level)}));
    Lines lines;
    lines.add(is_of_person ? "In " + place + " the person has selected " + part.words + "."
                           : sentence(part.words) + " of " + place + ".");
    Elements all(bench, text_of(part.level["file"]));
    all.add(part.around["elements"].elements());
    all.sort();
    if (!all.write(lines, first, "These elements", text)) return false;
    lines.add(part.connections).add(part.matches).add(volts_text(part.around["volts"]));
    lines.add(checks_here(checks, part.level, bench, [&](const Value& check) {
        return check.has("element") ? part.elements.count(text_of(check["element"])) != 0
                                    : part.nets.count(text_of(check["net"])) != 0;
    }));
    text = lines.text();
    return true;
}

bool selected_text(Bench& bench, const string& path, const Selection& selection, string& text) {
    Part part;
    if (!read(bench, path, selection, "The nets that are selected", part, text)) return false;
    Elements all(bench, text_of(part.level["file"]));
    all.add(part.around["elements"].elements());
    all.sort();
    if (all.size() == 1 && selection.nets.empty()) {
        text = "Selected: " + path_of(path, text_of(all[0]["name"])) + ", line " +
               std::to_string(number_of(all[0]["line"])) + ": " + line_of(all[0]);
        return true;
    }
    if (all.size() == 0 && selection.nets.size() == 1) {
        Value net;
        if (!read_answer(bench.navigator().net(path, selection.nets.front(), 0), net, text)) {
            return false;
        }
        text = "Selected: the net " + text_of(net["whole"]);
        return true;
    }
    const bool is_all = all.size() <= kFew;
    Lines lines;
    lines.add("Selected: " + part.words + " of this level" +
              (is_all ? ""
                      : ". circuit_level with selected: true has all of them, and their nets. The "
                        "first " +
                            std::to_string(kFew)) +
              ":");
    for (size_t k = 0; k < std::min(kFew, all.size()); ++k) lines.add(all.line(k));
    if (is_all) lines.add(part.connections).add(part.matches);
    text = lines.text();
    return true;
}

} // namespace spice::agent
