// The answer `resolve_model`: which card the engine chooses for an element,
// what the choice compared, and the card's items with their chains.
#include "query/resolve_model.h"

#include <algorithm>
#include <cmath>

#include "eval/expr.h"
#include "query/element.h"
#include "query/other_runs.h"
#include "query/paths.h"
#include "query/reasons.h"
#include "query/show.h"
#include "query/values.h"
#include "spice/levels.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

void add(std::vector<string>& caveats, std::vector<string> more) {
    for (string& caveat : more) caveats.push_back(std::move(caveat));
}

// ----------------------------------------------------------- the wording

// On each answer with a card
const char* const kScopeRule =
    "the parameters of a card are evaluated where the card is defined: a top-level card with "
    "the top-level parameters, a card inside a subckt with the parameters of that subckt's "
    "instance on this path (HSPICE does so: decks `q_limits_mac_*` and `q_limits_nested_*` of "
    "`scripts/hspice_kit` for the limits of a bin, and the card kit `scripts/hspice_kit/cards` "
    "for the other parameters)";

const char* const kAsWritten =
    "these are the values written on the card: the simulator derives the values that a device "
    "uses from them (the `l…`, `w…` and `p…` terms of a binned model with Leff and Weff, the "
    "temperature, the defaults of the parameters that the card does not set), and those are "
    "not computed";

const char* const kProtected =
    "the deck has a `.prot` region, which the loader does not read: a card defined there is "
    "not seen";

const char* const kKnownGap =
    "HSPICE evaluates the limits of a bin in the instance of the first MOSFET that looks at the "
    "bin (breadth-first)";

string not_set(string_view name) {
    return "the card does not set " + ticked(name) +
           ": the simulator uses the model's default for it, which this tool does not know";
}

string set_twice(string_view name, const std::vector<std::uint32_t>& lines) {
    string shown;
    for (std::uint32_t line : lines) {
        if (!shown.empty()) shown += ", ";
        shown += std::to_string(line);
    }
    const char* rule = is_limit(ascii_lower(name))
                           ? "HSPICE uses the first one for a limit of a bin (deck `mdl_dup_keys`)"
                           : "HSPICE uses the last one (card kit deck `c_dup_key`, probed for "
                             "`vth0`; golden `ind_level_twice` for the `level` of an `L` card)";
    return "the card sets " + ticked(name) + " " + std::to_string(lines.size()) +
           " times (lines " + shown + "): " + rule;
}

string set_again(string_view name, std::uint32_t line) {
    return "the card sets " + ticked(name) + " again, on line " + std::to_string(line) +
           ": HSPICE uses the last one (card kit deck `c_dup_key`, probed for `vth0`)";
}

// Why the element at `path` has no model to answer about
string no_model(string_view path, const ElementLine& line) {
    const string shown = ticked(path);
    switch (line.kind()) {
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor:
        return shown + " has no model: a word after the nodes of a " +
               kind_name(line.kind(), line.name()) +
               " line is a model only when a `.model` card of that name and of the type of the "
               "line is on its instance path (golden `res_model`), and this line has none";
    case RecordKind::SubcktCall:
        return shown + " is a subckt instance: an `X` line has no model card (resolve_element "
                       "gives its parameters)";
    case RecordKind::OtherElement:
        return shown + " is an element of a type that the parser does not read: its model is "
                       "not known";
    case RecordKind::ControlledSource:
        return shown + " is a controlled source: it has no model card";
    case RecordKind::MutualInductor:
        return shown + " is a mutual inductor: it has no model card";
    default: break;
    }
    return shown + " is a " + kind_name(line.kind(), line.name()) + ": it has no model card";
}

// ------------------------------------------------------- the known gap

// A name that a bin limit reads, which a level below the bin binds to
// another definition
struct BoundBelow {
    string name;
    string scope; // of the level that defines it for the level below
};

void names_read(const Expr& expr, std::vector<string>& names) {
    if (expr.kind == Expr::Kind::Name &&
        std::find(names.begin(), names.end(), expr.name) == names.end()) {
        names.push_back(expr.name);
    }
    for (const Expr& part : expr.parts) names_read(part, names);
}

// The definition of `name` that `scope` reads: the first step of its trace
bool definition_of(const ParamScope& scope, string_view name, TraceStep& out) {
    Trace trace;
    scope.get(name, &trace);
    if (trace.steps.empty()) return false;
    out = std::move(trace.steps.front());
    return true;
}

// The names that `value`, evaluated at the level `at`, reads and that the
// level `below` binds to another definition (models/selector.h, the known
// gap)
std::vector<BoundBelow> bound_below(const Values& values, ValueRef value, std::size_t at,
                                    std::size_t below) {
    std::vector<BoundBelow> found;
    Expr expr;
    EvalError error;
    if (at >= below || value.is_number || !parse_expr(value.expr, expr, error)) return found;
    std::vector<string> names;
    names_read(expr, names);
    const InstancePath& levels = values.found().levels;
    for (const string& name : names) {
        TraceStep low;
        TraceStep high;
        if (!definition_of(*levels[below].scope, name, low)) continue;
        const bool same = definition_of(*levels[at].scope, name, high) &&
                          high.height == low.height && high.origin.file == low.origin.file &&
                          high.origin.key.start == low.origin.key.start;
        if (!same) found.push_back({name, values.scope(low.height)});
    }
    return found;
}

// The limits of `bins` that a level below them reads otherwise
void limits_read_below(const Values& values, const std::vector<const Bin*>& bins,
                       std::size_t level, std::size_t mos_level, std::vector<BoundBelow>& names) {
    for (const Bin* bin : bins) {
        const Item<Model>& card = *bin->model;
        for (const KeyValue& item : card->params) {
            if (!is_limit(ascii_lower(card.text(item.key)))) continue;
            for (BoundBelow& name :
                 bound_below(values, value_ref(*card.file, item.value), level, mos_level)) {
                auto same = [&](const BoundBelow& known) { return known.name == name.name; };
                if (std::none_of(names.begin(), names.end(), same)) names.push_back(name);
            }
        }
    }
}

// --------------------------------------------------------- the choice

// The card chosen, and the level of the path whose scope evaluates it
struct Choice {
    const Item<Model>* card = nullptr; // null: `why` says why
    std::size_t level = 0;
    string why;
    std::vector<string> caveats;
};

// The caveat of the known gap of models/selector.h, when the limits of the
// bins looked at above the MOSFET's level read a name that its level binds
// otherwise. The search ended at the level `last` with `card` (null: no
// card, all levels looked at).
void gap_caveat(const Values& values, const PathElement& element, string_view model,
                std::size_t last, const Item<Model>* card, std::vector<string>& caveats) {
    const std::string key = ascii_lower(model);
    std::vector<BoundBelow> names;
    for (std::size_t k = element.level; k-- > last;) {
        const ModelIndex& index = *element.path[k].models;
        auto bins = index.bins.find(key);
        if (bins == index.bins.end()) continue;
        std::vector<const Bin*> looked_at;
        bool chosen = false;
        for (const Bin& bin : bins->second) {
            if (chosen) break;
            looked_at.push_back(&bin);
            chosen = bin.model == card;
        }
        // an exact card at its level is chosen before its bins
        if (k == last && card != nullptr && !chosen) continue;
        limits_read_below(values, looked_at, k, element.level, names);
    }
    if (names.empty()) return;
    string more;
    if (names.size() > 1) more = " (and " + std::to_string(names.size() - 1) + " more names)";
    caveats.push_back("the limits of the bins read " + ticked(names[0].name) + more +
                      ", which a level below the bins also defines (" + ticked(names[0].scope) +
                      " on this path): " + kKnownGap +
                      ", so for that MOSFET its choice can differ (known gap, "
                      "`scripts/hspice_kit/README.md`); this choice uses the limits where the "
                      "bins are defined, as the model selector does");
}

Choice choose_bin(Readers& readers, const Values& values, const PathElement& element,
                  BinChoice& selection) {
    Choice choice;
    Selector& selector = readers.models;
    const MosLine mos = selector.read(*element.line, element.path);
    Selection chosen;
    SelectError error;
    if (selector.select(mos, element.path, chosen, error)) {
        choice.card = chosen.model;
        choice.level = chosen.level;
        selection.by = chosen.binned ? "bin" : "exact";
        selection.has_l = selection.has_w = selection.has_nf = true;
        selection.l = chosen.l;
        selection.w = chosen.w;
        selection.nf = chosen.nf;
        selection.bins_passed = chosen.bins_passed;
        for (const spice::BinRange& range : selector.ranges(mos, element.path, chosen)) {
            selection.ranges.push_back({string(range.name), range.value, range.min, range.max});
        }
        gap_caveat(values, element, mos.model_name(), chosen.level, chosen.model,
                   choice.caveats);
        return choice;
    }
    choice.why = error.kind == SelectError::Kind::Eval
                     ? error.name + ": " +
                           why_no_value(error.error, values.session().has_protected())
                     : error.message();
    Size size;
    SelectError unread;
    if (mos.size(*element.path.back().scope, selector.options(), size, unread)) {
        selection.has_l = selection.has_w = selection.has_nf = true;
        selection.l = size.l;
        selection.w = size.w;
        selection.nf = std::fmax(size.nf, 1.0); // as Selection::nf
    }
    if (error.kind == SelectError::Kind::NoBin) {
        selection.bins_passed = error.count;
        gap_caveat(values, element, mos.model_name(), 0, nullptr, choice.caveats);
    }
    return choice;
}

// The card `name` that the definition of `holder` sees as written: in it,
// in the definitions it is written in, then at the top level
const Item<Model>* written_card(Readers& readers, const Session& session,
                                const SubcktDef* holder, string_view name) {
    const std::vector<const Level*> no_branches;
    InstancePath levels;
    for (const SubcktDef* def = holder; def != nullptr; def = def->parent) {
        levels.insert(levels.begin(), PathLevel{nullptr, &def->body, &no_branches, nullptr});
    }
    levels.insert(levels.begin(), PathLevel{nullptr, &session.netlist().top,
                                            &session.top().active.branches, nullptr});
    std::size_t level = 0;
    return readers.cards.find(levels, name, level);
}

Choice choose_card(Readers& readers, const Session& session, const PathElement& element) {
    Choice choice;
    const ElementLine& line = *element.line;
    const string_view model = element.values.model;
    const string kind = kind_name(line.kind(), line.name());
    const LineCard found = readers.cards.line_card(element.path, line.kind(), model);
    if (found.status == LineCard::Status::NoCard) {
        choice.why =
            "no `.model " + string(model) + "` card is on the instance path of the element";
        return choice;
    }
    const Item<Model>& card = *found.card;
    if (found.status == LineCard::Status::WrongType) {
        choice.why = "the nearest card " + ticked(card.text(card->name)) +
                     " on the instance path of the element (" +
                     loc_text(session, card.file, card->name.line) + ") is of the type " +
                     ticked(card.text(card->type_text)) + ", which a " + kind +
                     " line cannot use";
        return choice;
    }
    choice.card = &card;
    choice.level = found.level;
    // For an R line HSPICE takes the card on the instance path (card kit
    // deck `c_r_dynamic`); for other kinds this was not probed.
    const Item<Model>* seen = written_card(readers, session, element.holder, model);
    if (line.kind() != RecordKind::Resistor && seen != nullptr && seen != &card) {
        choice.caveats.push_back(
            "the card is looked up along the instance path, as HSPICE looks up the card of a "
            "MOSFET (deck `q_model_dynamic` of `scripts/hspice_kit`); for a " + kind +
            " this was not probed, and the card " + ticked(model) +
            " that the definition of the line sees is the one at " +
            loc_text(session, seen->file, (*seen)->name.line));
    }
    return choice;
}

// ------------------------------------------------------------ the card

// The level, of `at` and its active branches, whose models hold `card`
const Level& level_of(const PathLevel& at, const Item<Model>& card) {
    auto holds = [&](const Level& level) {
        for (const Item<Model>& model : level.models) {
            if (&model == &card) return true;
        }
        return false;
    };
    for (const Level* branch : *at.branches) {
        if (holds(*branch)) return *branch;
    }
    return *at.level;
}

std::vector<string> card_caveats(const Session& session, const Values& values, const Choice& choice,
                                 double scalm) {
    const Item<Model>& card = *choice.card;
    const string_view name = card.text(card->name);
    const SubcktDef* def = values.found().steps[choice.level].def;
    std::vector<string> caveats{kScopeRule, kAsWritten};
    std::size_t cards = 0;
    for (const Item<Model>& other : level_of(values.found().levels[choice.level], card).models) {
        if (equals_ignore_case(other.text(other->name), name)) ++cards;
    }
    if (cards > 1) {
        caveats.push_back("HSPICE rejects this deck: " + ticked(name) +
                          " names more than one card in " + ticked(def_name(def)) +
                          " (diagnostic `duplicate_model`); this answer uses the last");
    }
    if (def == nullptr) add(caveats, model_alter_caveats(session, name));
    if (scalm != 1.0) {
        caveats.push_back("`.option scalm` is " + short_number(scalm) +
                          ": HSPICE multiplies the geometric parameters of a card by it (the "
                          "limits in `selection` are multiplied); the values in `params` are as "
                          "written");
    }
    return caveats;
}

// With no names, every item; else, for each name (any case, each once), its
// items or a missing one (`item` null, `missing` the name as asked).
struct Entry {
    const KeyValue* item = nullptr;
    string missing;
};

std::vector<Entry> card_entries(const Item<Model>& card, const std::vector<string>& names) {
    std::vector<Entry> entries;
    std::vector<string> seen;
    for (const string& name : names) {
        const string_view wanted = trim_end(trim_start(name));
        const string key = ascii_lower(wanted);
        if (wanted.empty() || std::find(seen.begin(), seen.end(), key) != seen.end()) continue;
        seen.push_back(key);
        const std::size_t before = entries.size();
        for (const KeyValue& item : card->params) {
            if (equals_ignore_case(card.text(item.key), wanted)) entries.push_back({&item, {}});
        }
        if (entries.size() == before) entries.push_back({nullptr, string(wanted)});
    }
    if (!seen.empty()) return entries;
    for (const KeyValue& item : card->params) entries.push_back({&item, {}});
    return entries;
}

// One item, evaluated at the card's level. HSPICE uses the first item of a
// bin limit, the last of any other key (deck `mdl_dup_keys`, card kit deck
// `c_dup_key`).
Resolved card_item(const Values& values, const Choice& choice, std::size_t mos_level,
                   const KeyValue& item) {
    const Item<Model>& card = *choice.card;
    const string name(card.text(item.key));
    const bool limit = is_limit(ascii_lower(name));
    std::vector<std::uint32_t> lines;
    const KeyValue* last = nullptr;
    for (const KeyValue& other : card->params) {
        if (!equals_ignore_case(card.text(other.key), name)) continue;
        lines.push_back(other.value.text().line);
        last = &other;
    }
    const ValueRef value = value_ref(*card.file, item.value);
    ChainStep step;
    step.kind = StepKind::ModelParam;
    step.scope = values.scope(choice.level);
    step.name = name;
    step.text = written(*card.file, item.value.text());
    step.has_loc = true;
    step.loc = values.session().loc(card.file, item.value.text().line);
    Resolved out = values.value(choice.level, value, Origin::Kind::Card, step);
    if (out.has_value && !std::isfinite(out.value)) {
        out.has_value = false;
        out.unresolved =
            "the value is out of the range of a 64-bit float (an overflow): not resolved";
    }
    if (lines.size() > 1) out.caveats.push_back(set_twice(name, lines));
    if (limit) {
        for (const BoundBelow& found : bound_below(values, value, choice.level, mos_level)) {
            out.caveats.push_back(ticked(found.name) + " is also defined below the card, in " +
                                  ticked(found.scope) + " on this path: " + kKnownGap +
                                  ", not where the bin is defined, so for that MOSFET this "
                                  "limit can differ (known gap, `scripts/hspice_kit/README.md`); "
                                  "this value is the one where the card is defined");
        }
    }
    if (&item != last && !limit) {
        out.has_value = false;
        out.unresolved = set_again(name, last->value.text().line);
    }
    return out;
}

bool fill_card(const Values& values, const Choice& choice, std::size_t mos_level,
               const std::vector<string>& names, const Page& page, ModelParams& answer,
               QueryError& error) {
    const Item<Model>& card = *choice.card;
    const std::vector<Entry> entries = card_entries(card, names);
    PageRange range;
    if (!page_range(entries.size(), page, range, error)) return false;
    answer.params = paged<Resolved>(range, page);
    for (std::size_t at = range.first; at < range.last; ++at) {
        const Entry& entry = entries[at];
        if (entry.item != nullptr) {
            answer.params.items.push_back(card_item(values, choice, mos_level, *entry.item));
        } else {
            answer.params.items.push_back(Values::failed(entry.missing, not_set(entry.missing)));
        }
    }
    answer.has_card = true;
    answer.card.name = string(card.text(card->name));
    answer.card.type = string(card.text(card->type_text));
    answer.card.def = def_name(values.found().steps[choice.level].def);
    answer.card.scope = values.scope(choice.level);
    answer.card.loc = values.session().loc(card.file, card->name.line);
    answer.card.params_total = card->params.size();
    return true;
}

bool has_model(const ElementLine& line, const ElementValues& values) {
    switch (line.kind()) {
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor:
    case RecordKind::Mosfet:
    case RecordKind::Bjt:
    case RecordKind::Diode: return !values.model.empty();
    default: return false;
    }
}

} // namespace

bool resolve_model(const Session& session, string_view path, const std::vector<string>& names,
                   const Page& page, ModelParams& answer, QueryError& error) {
    return session.with_readers([&](Readers& readers) {
        FoundPath found;
        if (!find_path(session, readers, path, PathWant::Element, found, error)) return false;
        if (found.parasitic != nullptr) {
            const bool resistor = found.parasitic->letter == dspf::RcLetter::R;
            return bad_argument(error, ticked(ascii_lower(trim_end(trim_start(path)))) +
                                           " is a parasitic " +
                                           (resistor ? "resistor" : "capacitor") +
                                           " of a DSPF: it has no model card");
        }
        if (found.element == nullptr) {
            return bad_argument(error, "the path is empty: it names the root, not an element");
        }
        PathElement element;
        read_element(readers, found, element);
        const ElementLine& line = *element.line;
        if (!has_model(line, element.values)) {
            return bad_argument(error, no_model(found.path, line));
        }

        const Values values(session, found);
        answer = ModelParams{};
        answer.path = found.path;
        answer.kind = kind_name(line.kind(), line.name());
        answer.model = string(element.values.model);
        answer.caveats = reading_caveats(found, path);
        add(answer.caveats, line_caveats(found, readers));
        add(answer.caveats, parhier_alter_caveats(session));
        add(answer.caveats, path_alter_caveats(session, found));
        add(answer.caveats, values.multiplier_caveats(element.level));

        answer.has_selection = line.kind() == RecordKind::Mosfet;
        const Choice choice = answer.has_selection
                                  ? choose_bin(readers, values, element, answer.selection)
                                  : choose_card(readers, session, element);
        add(answer.caveats, choice.caveats);
        if (session.has_protected()) answer.caveats.push_back(kProtected);
        if (choice.card == nullptr) {
            answer.unresolved = choice.why;
            return true;
        }
        add(answer.caveats,
            card_caveats(session, values, choice, readers.models.options().scalm));
        return fill_card(values, choice, element.level, names, page, answer, error);
    });
}

} // namespace spice::query
