// `circuit_values`: what a value is, and why: of a device those on its line and its model card, of
// a level its parameters. Each one comes with the definitions that gave it.
#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

#include "agent/answers.h"
#include "agent/lines.h"
#include "agent/rows.h"
#include "query/resolve_element.h"
#include "query/resolve_model.h"
#include "query/resolve_param.h"
#include "scan/number.h"
#include "text/chars.h"
#include "view/pattern.h"

namespace spice::agent {

using query::ChainStep;
using query::Resolved;
using query::StepKind;
using std::size_t;
using std::string;
using std::string_view;

namespace {

constexpr size_t kMostValues = 60; // that nobody has asked for by name
constexpr size_t kMostSteps = 12;  // of one value among several

bool is_number(string_view text) {
    ScannedNumber number;
    return scan_number(trim(text), number) && number.len == trim(text).size();
}

// `2*wn`: its value is worth to be told beside it
bool is_formula(string_view text) {
    return !is_number(text) && text.find_first_of("*/+-()?") != string_view::npos;
}

class Teller {
  public:
    // `top`: what the paths of the library have to begin with here (view::Navigator::signals_at)
    Teller(Bench& bench, string top) : bench_(bench), top_(std::move(top)) {}

    // `w = 4u`, and below it each definition that took part in it. In one line: `l = 100n, on its
    // line (ldo.sp:13)`
    void add(const Resolved& one, size_t most_steps) {
        add_caveats(one.caveats);
        if (one.has_value && one.chain.size() == 1 && is_number(one.chain[0].text) &&
            equals_ignore_case(one.chain[0].name, one.name)) {
            lines_.add(one.name + " = " + si(one.value) + ", " + place_of_step(one.chain[0]));
            return;
        }
        lines_.add(one.name + (one.has_value ? " = " + si(one.value)
                                             : " has no value: " + short_text(one.unresolved)));
        for (size_t k = 0; k < one.chain.size(); ++k) {
            if (k == most_steps) {
                lines_.add("  … and " + whole(one.chain.size() - k) +
                           " more definitions (ask for this one alone)");
                break;
            }
            lines_.add("  " + step_text(one.chain[k], one.name));
        }
    }
    void add_caveats(const std::vector<string>& caveats) {
        for (const string& one : caveats) {
            if (std::find(caveats_.begin(), caveats_.end(), one) == caveats_.end()) {
                caveats_.push_back(one);
            }
        }
    }
    void add_line(string line) { lines_.add(std::move(line)); }
    bool is_empty() const { return lines_.is_empty(); }
    Texts lines() const {
        Lines all = lines_;
        return all.add(notes_of(caveats_)).lines();
    }

  private:
    // (a file in the folder of the agent is named without its path)
    string short_text(const string& text) const {
        string told = in_tool_words(text);
        const string folder = bench_.folder() + "/";
        for (size_t at = 0; folder.size() > 1 && (at = told.find(folder, at)) != string::npos;) {
            told.erase(at, folder.size());
        }
        return told;
    }

    // The path of an instance, as the netlist writes it
    string path_text(const string& scope) const {
        string path;
        const string whole = top_.empty() ? scope : scope.empty() ? top_ : top_ + "." + scope;
        if (scope.find('(') != string::npos) return scope;
        return view::NameReader(bench_.navigator()).read_path(whole, path) ? level_name(path)
                                                                           : whole;
    }

    string kind_of_step(const ChainStep& step) const {
        switch (step.kind) {
        case StepKind::InstanceOverride: return "on the line of " + path_text(step.scope);
        case StepKind::LocalParam: return "a .param in " + path_text(step.scope);
        case StepKind::SubcktDefault: return "the default of the cell of " + path_text(step.scope);
        case StepKind::GlobalParam: return "a .param of the top level";
        case StepKind::Sweep: return "the first value of a sweep";
        case StepKind::ParamFunction: return "a function";
        case StepKind::ElementParam: return "on its line";
        case StepKind::ModelParam: return "in the model card";
        case StepKind::Builtin: return "given by HSPICE";
        }
        return "";
    }

    string place_of_step(const ChainStep& step) const {
        return kind_of_step(step) +
               (step.has_loc ? " (" + bench_.place(step.loc.file, step.loc.line) + ")" : "");
    }

    // `value`: the name of the one that is told
    string step_text(const ChainStep& step, const string& value) const {
        const bool is_function = step.kind == StepKind::ParamFunction;
        // (the value of a source is that of its waveform at the start)
        const bool is_other =
            step.kind == StepKind::ElementParam && !equals_ignore_case(step.name, value);
        const bool is_told =
            step.has_value && !is_other && (step.text.empty() || is_formula(step.text));
        return (is_function ? step.text
                            : step.name + (step.text.empty() ? "" : " = " + step.text)) +
               (is_told ? " = " + si(step.value) : "") + ", " + place_of_step(step);
    }

    Bench& bench_;
    const string top_;
    Lines lines_;
    std::vector<string> caveats_;
};

// Which values are asked for
class Wanted {
  public:
    explicit Wanted(const Texts* names) {
        if (names != nullptr) names_ = *names;
    }
    bool is_all() const { return names_.empty(); }
    const Texts& names() const { return names_; }
    bool has_pattern() const {
        return std::any_of(names_.begin(), names_.end(),
                           [](const string& one) { return view::is_pattern(one); });
    }
    bool has(string_view name) const {
        return std::any_of(names_.begin(), names_.end(),
                           [&](const string& one) { return means(one, name); });
    }
    // `one`: a name or a pattern
    static bool means(string_view one, string_view name) {
        return view::is_pattern(one) ? view::fits_pattern(name, one)
                                     : equals_ignore_case(one, name);
    }

  private:
    Texts names_;
};

// `nch.3, the bin for l=30n (28n to 40n) and w=1u (900n to 1.35u), nmos, 310 values (pdk.lib:120)`
string card_text(const query::ModelParams& model, const Bench& bench) {
    const query::ModelCard& card = model.card;
    string text = card.name;
    if (model.has_selection && model.selection.by == "bin") {
        Texts ranges;
        for (const query::BinRange& one : model.selection.ranges) {
            ranges.push_back(one.name + "=" + si(one.value) + " (" + si(one.min) + " to " +
                             si(one.max) + ")");
        }
        text += ", the bin for " + joined(ranges, " and ");
    }
    return text + ", " + card.type + ", " + count(card.params_total, "value") + " (" +
           bench.place(card.loc.file, card.loc.line) + ")";
}

// The one transistor in a cell that stands for a device of a PDK, by its path. Empty: it has none,
// or several
string transistor_in(Bench& bench, string level) {
    for (size_t depth = 0; depth < 8; ++depth) {
        Value inside;
        string fault;
        if (!read_answer(bench.navigator().children(level, 200), inside, fault)) return "";
        const Value* only = nullptr;
        size_t transistors = 0;
        for (const Value& one : inside["elements"].elements()) {
            if (!view::is_transistor(kind_of(one))) continue;
            ++transistors;
            only = &one;
        }
        if (transistors != 1) return "";
        level = path_of(text_of(inside["path"]), text_of((*only)["name"]));
        if (!only->has("cell")) return level;
    }
    return "";
}

// The values of a level, or of a device in it
class ValuesOf {
  public:
    ValuesOf(Bench& bench, const string& level, const Texts* names)
        : bench_(bench), level_(level), session_(bench.navigator().signals_at(level, scope_)),
          top_(top_of(level, scope_)), teller_(bench, top_), wanted_(names) {}

    // The parameters of the level
    void add_parameters();
    // What is on the line of a device. False: `fault`
    bool add_line_of(const string& name, string& fault);
    // Its model card: which one it is, and what is asked for of it. `path`: of the device
    void add_card_of(const string& path);

    // The answer, below `title`. `nothing`: what it says when there is no value at all. False:
    // nothing of what was asked for is there
    bool tell(const string& title, const string& nothing, string& text) const;

  private:
    // `TOP` of the level `TOP.X1`, which is `X1` in the session
    static string top_of(const string& level, const string& scope) {
        const string top = level.substr(0, level.size() - scope.size());
        return top.substr(0, scope.empty() || top.empty() ? top.size() : top.size() - 1);
    }
    size_t steps_of_each(size_t values) const { return values == 1 ? 1000 : kMostSteps; }
    Texts missing() const;

    Bench& bench_;
    const string level_;
    string scope_; // its path from the root of the session
    const query::Session& session_;
    const string top_; // the cell that the path starts with, in a file of cells alone
    Teller teller_;
    const Wanted wanted_;
    Texts found_, others_; // the names that were told, and those that were not asked for
    Lines more_;           // behind the values
};

void ValuesOf::add_parameters() {
    const std::vector<string> own = bench_.navigator().parameter_names(level_);
    Texts asked;
    for (const string& name : own) {
        (wanted_.is_all() || wanted_.has(name) ? asked : others_).push_back(name);
    }
    for (const string& name : wanted_.names()) { // (the line gives `m`, and levels above others)
        const bool is_there = std::any_of(asked.begin(), asked.end(), [&](const string& one) {
            return equals_ignore_case(one, name);
        });
        if (!is_there && !view::is_pattern(name)) asked.push_back(name);
    }
    const size_t most = wanted_.is_all() ? kMostValues : 1000;
    for (size_t k = 0; k < asked.size() && k < most; ++k) {
        Resolved value;
        query::QueryError error;
        if (!query::resolve_param(session_, scope_, asked[k], value, error)) continue;
        found_.push_back(asked[k]);
        teller_.add(value, steps_of_each(asked.size()));
    }
    if (asked.size() > most) {
        const Texts rest(asked.begin() + static_cast<std::ptrdiff_t>(most), asked.end());
        more_.add("… and " + whole(rest.size()) +
                  " more (names finds them, also with * and ?): " + first_of(rest, 40));
    }
}

bool ValuesOf::add_line_of(const string& name, string& fault) {
    query::ElementParams line;
    query::QueryError error;
    if (!query::resolve_element(session_, path_of(scope_, name), line, error)) {
        fault = tool_text(error.message) + ".";
        return false;
    }
    std::vector<const Resolved*> values;
    for (const Resolved& one : line.params) {
        if (wanted_.is_all() || wanted_.has(one.name)) {
            values.push_back(&one);
        } else {
            others_.push_back(one.name);
        }
    }
    for (const Resolved* one : values) {
        found_.push_back(one->name);
        teller_.add(*one, steps_of_each(values.size()));
    }
    teller_.add_caveats(line.caveats);
    return true;
}

void ValuesOf::add_card_of(const string& path) {
    // (what the line has of them is told already)
    if (!wanted_.is_all() && !wanted_.has_pattern() && missing().empty()) return;
    query::ModelParams model;
    query::QueryError error;
    query::Page page;
    page.limit = wanted_.is_all() ? 1 : 1000000;
    const string from_root = path.substr(top_.empty() ? 0 : top_.size() + 1);
    if (!query::resolve_model(session_, from_root, {}, page, model, error)) return;
    if (!model.has_card) {
        teller_.add_line("It has no model card. " + tool_text(model.unresolved) + ".");
        return;
    }
    teller_.add_line("Its model card: " + card_text(model, bench_));
    if (wanted_.is_all()) {
        if (model.card.params_total > 0) {
            more_.add("(names tells values of the card: vth0, or vth* for all that begin so.)");
        }
        return;
    }
    std::vector<const Resolved*> values;
    for (const Resolved& one : model.params.items) {
        if (wanted_.has(one.name)) {
            values.push_back(&one);
        } else {
            others_.push_back(one.name);
        }
    }
    for (const Resolved* one : values) {
        found_.push_back(one->name);
        teller_.add(*one, steps_of_each(values.size()));
    }
    const std::vector<string> usual = query::usual_card_caveats();
    for (const string& one : model.caveats) {
        if (std::find(usual.begin(), usual.end(), one) == usual.end()) teller_.add_caveats({one});
    }
}

// Those that were asked for and are not there
Texts ValuesOf::missing() const {
    Texts names;
    for (const string& one : wanted_.names()) {
        const bool is_there = std::any_of(found_.begin(), found_.end(), [&](const string& name) {
            return Wanted::means(one, name);
        });
        if (!is_there) names.push_back(one);
    }
    return names;
}

bool ValuesOf::tell(const string& title, const string& nothing, string& text) const {
    Lines lines;
    lines.add(title).add(teller_.lines()).add(more_.lines());
    if (wanted_.is_all() && lines.lines().size() == 1) lines.add(nothing);
    if (const Texts names = missing(); !names.empty()) {
        lines.add("There is no value " + joined(names, " and no ") + " here." +
                  (others_.empty() ? "" : " There are: " + first_of(others_, 40)));
    }
    text = lines.text();
    return wanted_.is_all() || !found_.empty();
}

} // namespace

bool values(Bench& bench, const Given& given, string& text) {
    const string* path = given.text("path");
    const Texts* names = given.texts("names");
    view::Named named;
    const bool is_element =
        path != nullptr &&
        view::NameReader(bench.navigator()).read(*path, {bench.level()}, named) &&
        named.what == view::Named::What::Element;
    Value one;
    if (is_element && !named.has_level) {
        ValuesOf device(bench, named.at, names);
        const string whole_name = path_of(named.at, named.name);
        if (!read_answer(bench.navigator().element(named.at, named.name), one, text) ||
            !device.add_line_of(named.name, text)) {
            return false;
        }
        device.add_card_of(whole_name);
        return device.tell(path_of(named.at, line_of(one["element"])) + " (" +
                               bench.place_of(one["element"]) + ")",
                           "Its line has no value.", text);
    }
    string level;
    if (!bench.find_level(path, level, text) ||
        !read_answer(bench.navigator().children(level, 0), one, text)) {
        return false;
    }
    ValuesOf all(bench, level, names);
    all.add_parameters();
    string title =
        level.empty() ? "The top level"
                      : level + ", cell " + text_of(one["cell"]) + " (" + bench.place_of(one) + ")";
    if (is_element && !view::is_block(named.kind)) { // (a cell of a PDK that is one transistor)
        if (const string inside = transistor_in(bench, level); !inside.empty()) {
            title += ", with the transistor " + inside + " in it";
            all.add_card_of(inside);
        }
    }
    return all.tell(title + ":", "It has no parameters.", text);
}

} // namespace spice::agent
