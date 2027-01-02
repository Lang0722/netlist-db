#include "agent/lines.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "agent/rows.h"
#include "deck/paths.h"
#include "scan/number.h"
#include "text/chars.h"
#include "view/kinds.h"

namespace spice::agent {

using std::size_t;
using std::string;
using std::string_view;

namespace {

bool is_name(string_view text) {
    return std::all_of(text.begin(), text.end(), [](char c) {
        return is_ascii_letter(c) || is_ascii_digit(c) || c == '_' || c == '.' || c == ':' ||
               c == '/';
    });
}

// `1`, `n2`: the pins of a line have no names of their own
bool is_pin_number(string_view pin) {
    if (!pin.empty() && (pin[0] == 'n' || pin[0] == 'N')) pin.remove_prefix(1);
    return !pin.empty() && std::all_of(pin.begin(), pin.end(), is_ascii_digit);
}

bool is_left_out(string_view kind, string_view param) {
    return kind != "block" && signal::is_layout(param);
}

// (a simulator writes `5.55e-88` for nothing)
string at_point(const Value& value) {
    const double x = real_of(value);
    return si(std::fabs(x) < 1e-18 ? 0 : x, 4);
}

// The operating point: `saturation id=20u vgs=0.5 …`; of a block the current from its supplies
string point_of(const Value& element, string_view kind) {
    const Value& op = element["op"];
    if (op.is_null()) return "";
    if (kind == "block") {
        Texts currents;
        const std::vector<Value>&pins = element["pins"].elements(), &into = op["into"].elements();
        for (size_t k = 0; k < pins.size() && k < into.size(); ++k) {
            const double x = into[k].number().value_or(0);
            if (x == 0 || text_of(pins[k][2]) != "supply") continue;
            currents.push_back(at_point(into[k]) + " from " + text_of(pins[k][1]));
        }
        return joined(currents);
    }
    Texts words;
    if (string region = text_of(op["region"]); !region.empty()) words.push_back(std::move(region));
    const auto add = [&](const string& name, const Value& value) {
        words.push_back(name + "=" + at_point(value));
    };
    if (view::is_transistor(kind)) {
        for (const char* name : {"id", "vgs", "vds", "vbs", "vth", "vdsat", "gm", "gds"}) {
            const Value& value = op[name];
            // (most often the bulk is on the source)
            if (value.is_null() || (name == string_view("vbs") && real_of(value) == 0)) continue;
            add(name, value);
        }
    } else {
        for (const auto& [name, value] : op.members()) {
            if (name != "region") add(name, value);
        }
    }
    return joined(words, " ");
}

// `pulse(0 1.8 1n …)`
string wave_of(const Value& element) {
    Texts values;
    for (const Value& one : element["values"].elements()) {
        values.push_back(one.string() != nullptr ? *one.string() : si(real_of(one)));
    }
    const bool is_part = number_of(element["numbers"]) > values.size();
    return text_of(element["wave"]) + "(" + joined(values, " ") + (is_part ? " …)" : ")");
}

} // namespace

string value_text(const Value& written, const Value& calculated) {
    const string* text = written.string();
    if (text == nullptr) return si(real_of(written));
    ScannedNumber number;
    if (const string_view word = trim(*text);
        scan_number(word, number) && number.len == word.size() && std::isfinite(number.value)) {
        const string number_text = si(number.value);
        const string used = calculated.is_null() ? number_text : si(real_of(calculated));
        return used == number_text ? used : used + " (written as " + number_text + ")";
    }
    return (is_name(*text) ? *text : "'" + *text + "'") +
           (calculated.is_null() ? "" : "=" + si(real_of(calculated)));
}

// --------------------------------------------------------------------- an element

string kind_of(const Value& element) {
    const string kind = text_of(element[element.has("device") ? "device" : "kind"]);
    const bool is_p = text_of(element["polarity"]) == "p";
    if (kind == "mosfet") return is_p ? "pmos" : "nmos";
    if (kind == "bjt") return is_p ? "pnp" : "npn";
    return kind == "instance" ? "block" : kind;
}

string about(const Value& element) {
    const string kind = kind_of(element), model = text_of(element["model"]),
                 cell = text_of(element["cell"]);
    const std::vector<Value>& pins = element["pins"].elements();
    const bool is_named = std::any_of(
        pins.begin(), pins.end(), [](const Value& pin) { return !is_pin_number(text_of(pin[0])); });
    std::vector<query::NamePair> nets;
    for (const Value& pin : pins) {
        nets.emplace_back(is_named ? text_of(pin[0]) + "=" : "", text_of(pin[1]));
    }
    Texts words = with_buses(nets);
    if (kind == "block") {
        const string unfit = text_of(element["unfit"]);
        words.push_back(!cell.empty()
                            ? cell
                            : (model.empty() ? "a cell" : model) +
                                  (unfit == "pins"   ? " (the cell has other pins)"
                                   : unfit == "loop" ? " (the cell is inside itself)"
                                                     : " (the netlist does not have it)"));
    } else if (!model.empty() || !cell.empty()) {
        words.push_back(model.empty() ? cell : model);
    } else if (!is_one_of(kind, {"resistor", "capacitor", "inductor", "vsource", "isource"})) {
        words.push_back("(" + string(view::words_for(kind)) + ")"); // (its name tells the others)
    }
    for (const char* list : {"params", "given"}) {
        for (const auto& [name, value] : element[list].members()) {
            if (is_left_out(kind, name)) continue;
            words.push_back(name + "=" + value_text(value, element["calculated"][name]));
        }
    }
    if (element.has("wave")) words.push_back(wave_of(element));
    if (const std::vector<Value>& controls = element["controls"].elements(); !controls.empty()) {
        Texts names;
        for (const Value& one : controls) names.push_back(text_of(one));
        words.push_back("controlled by " + joined(names));
    }
    if (const string point = point_of(element, kind); !point.empty()) words.push_back("| " + point);
    return joined(words, " ");
}

string line_of(const Value& element) { return text_of(element["name"]) + " " + about(element); }

void Elements::sort() {
    const bool is_one_file = std::all_of(all_.begin(), all_.end(), [&](const Value* one) {
        return !one->has("file") || text_of((*one)["file"]) == file_;
    });
    if (!is_one_file) return;
    std::stable_sort(all_.begin(), all_.end(), [](const Value* a, const Value* b) {
        return number_of((*a)["line"]) < number_of((*b)["line"]);
    });
}

string Elements::line(size_t k) const {
    const Value& one = *all_[k];
    const bool is_elsewhere = one.has("file") && text_of(one["file"]) != file_;
    return (is_elsewhere ? bench_.place_of(one) : std::to_string(number_of(one["line"]))) + " " +
           line_of(one);
}

string Elements::left_out(size_t from, size_t to) const {
    for (size_t k = from; k < to; ++k) {
        const Value& one = *all_[k];
        const string kind = kind_of(one);
        for (const char* list : {"params", "given"}) {
            for (const auto& member : one[list].members()) {
                if (!is_left_out(kind, member.first)) continue;
                return "(Values of the layout, as ad and pd, are left out: circuit_text shows the "
                       "lines as they are written.)";
            }
        }
    }
    return "";
}

bool Elements::has_point(size_t from, size_t to) const {
    for (size_t k = from; k < to; ++k) {
        if (all_[k]->has("op")) return true;
    }
    return false;
}

bool Elements::write(Lines& lines, size_t first, const string& words, string& fault) const {
    constexpr size_t kMost = 200;
    if (!starts_in(first, size(), fault)) return false;
    if (size() == 0) return true;
    Texts some;
    const size_t from = first - 1;
    for (size_t k = from; k < size() && some.size() < kMost; ++k) some.push_back(line(k));
    some.resize(fitting(some));
    string point;
    if (has_point(from, from + some.size())) {
        Value result;
        if (!read_answer(bench_.navigator().open_results(), result, fault)) return false;
        const string file = text_of(result["file"]);
        point = ", and behind | the operating point of " + string(spice::file_name(file));
    }
    lines.add(words + part_text(first, some.size(), size()) + ", with their lines" + point + ":");
    lines.add(some).add(left_out(from, from + some.size()));
    return true;
}

// --------------------------------------------------------- what has to match, checks

namespace {

string names_of(const Value& branch) {
    Texts names;
    for (const Value& one : branch["names"].elements()) names.push_back(text_of(one));
    return joined(names, "+");
}

// Its widths are not those of the first one, or something else is not
bool is_other(const Value& branch, bool is_mirror) {
    if (is_yes(branch["isOtherLength"]) || branch.has("model")) return true;
    return !is_mirror && branch.has("ratio") && std::fabs(real_of(branch["ratio"]) - 1) > 1e-4;
}

string match_text(const Value& match) {
    const bool is_mirror = text_of(match["kind"]) == "mirror";
    const std::vector<Value>& branches = match["branches"].elements();
    Texts names, ratios;
    bool is_off = false;
    for (const Value& one : branches) {
        names.push_back(names_of(one));
        ratios.push_back(one.has("ratio") ? plain(real_of(one["ratio"]), 3) : "?");
        is_off = is_off || is_other(one, is_mirror);
    }
    if (is_mirror) {
        return "Current mirror " + joined(names, " : ") + " = " +
               (is_off ? "do not match" : first_of(ratios, 8, " : "));
    }
    const bool is_known = branches.size() > 1 && branches[1].has("ratio");
    return "Differential pair " + joined(names) + " (" +
           (is_off     ? "do not match"
            : is_known ? "the same size"
                       : "sizes not known") +
           ")";
}

} // namespace

Texts top_cells(const Value& top) {
    std::vector<const Value*> cells;
    for (const Value& cell : top["elements"].elements()) cells.push_back(&cell);
    const auto size = [](const Value* cell) { return number_of((*cell)["mosfets"]); };
    std::stable_sort(cells.begin(), cells.end(),
                     [&](const Value* a, const Value* b) { return size(a) > size(b); });
    Texts lines;
    for (const Value* cell : cells) {
        lines.push_back(text_of((*cell)["name"]) + " (" + count(size(cell), "transistor") + ")");
    }
    return lines;
}

string to_match(const Value& matches, const std::function<bool(const string&)>& is_wanted) {
    Texts all;
    for (const Value& match : matches.elements()) {
        bool is_in = !is_wanted;
        for (const Value& branch : match["branches"].elements()) {
            for (const Value& name : branch["names"].elements()) {
                is_in = is_in || is_wanted(text_of(name));
            }
        }
        if (is_in) all.push_back(match_text(match));
    }
    return all.empty() ? "" : "To match: " + few_of(all, 40);
}

string volts_text(const Value& volts) {
    const auto& nets = volts.members();
    if (nets.empty()) return "";
    if (nets.size() > 200) return "(circuit_net tells the voltage of a net.)";
    Texts all;
    for (const auto& [net, value] : nets) all.push_back(net + "=" + si(real_of(value), 4));
    return "Voltages: " + joined(all, " ");
}

string check_kind(string kind) {
    std::replace(kind.begin(), kind.end(), '_', ' ');
    return kind;
}

string check_line(const Value& check, const Bench& bench) {
    const string path = text_of(check["path"]), cell = text_of(check["cell"]),
                 element = text_of(check["element"]), more = text_of(check["more"]);
    Texts places;
    if (!element.empty()) {
        places.push_back(path_of(path, element));
    } else if (check.has("path") || cell.empty()) {
        places.push_back(level_name(path));
    }
    if (!cell.empty()) {
        places.push_back("cell " + cell + (check.has("path") ? "" : ", which nothing uses"));
    }
    if (const std::uint64_t copies = number_of(check["copies"]); copies > 1) {
        places.push_back(count(copies, "copy", "copies"));
    }
    if (number_of(check["line"]) != 0) places.push_back(bench.place_of(check));
    return text_of(check["level"]) + ": " + text_of(check["title"]) +
           (more.empty() ? "" : ". " + more) + " [" + joined(places) + "]";
}

// The first of the checks, and that there are more
static Texts few_checks(const string& words, const Texts& checks) {
    constexpr size_t kMost = 20;
    Texts lines = with_rows(checks);
    const size_t all = lines.size();
    if (all == 0) return {};
    if (all > kMost) {
        lines.resize(kMost);
        lines.push_back("… and " + whole(all - kMost) + " more (circuit_checks)");
    }
    lines.insert(lines.begin(), words);
    return lines;
}

Texts checks_here(const Value& checks, const Value& level, const Bench& bench,
                  const std::function<bool(const Value& check)>& is_wanted) {
    Texts lines;
    for (const Value& check : checks["rows"].elements()) {
        if (check["definition"] == level["definition"] && (!is_wanted || is_wanted(check))) {
            lines.push_back(check_line(check, bench));
        }
    }
    return few_checks("Checks here:", lines);
}

Texts checks_of_line(const Value& checks, const string& path, const Bench& bench) {
    Texts lines;
    for (const Value& check : checks["line"].elements()) lines.push_back(check_line(check, bench));
    return few_checks("On the line of " + path + " itself, in the level above:", lines);
}

string found_text(const Value& checks) {
    return count(number_of(checks["errors"]), "error") + ", " +
           count(number_of(checks["warnings"]), "warning") + ", " +
           count(number_of(checks["notes"]), "note");
}

std::uint64_t found_count(const Value& checks) {
    return number_of(checks["errors"]) + number_of(checks["warnings"]) + number_of(checks["notes"]);
}

} // namespace spice::agent
