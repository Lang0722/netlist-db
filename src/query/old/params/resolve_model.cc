#include "query/old/params/resolve_model.h"

#include <unordered_map>
#include <unordered_set>

#include "models/bin_rules.h"
#include "query/old/dspf/element.h"
#include "query/old/other_runs.h"
#include "query/old/params/card_choice.h"
#include "query/old/params/format.h"
#include "query/old/params/path_m.h"
#include "query/old/params/resolver.h"
#include "query/old/paths/caveats.h"
#include "query/old/paths/walk.h"
#include "query/old/rcl.h"
#include "query/old/show.h"
#include "text/chars.h"

namespace spice::query::old {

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

string not_set(string_view name) {
    return "the card does not set " + ticked(name) +
           ": the simulator uses the model's default for it, which this tool does not know";
}

string set_twice(string_view name, const std::vector<std::uint32_t>& lines) {
    std::vector<string> shown;
    for (std::uint32_t line : lines) shown.push_back(std::to_string(line));
    const char* rule = is_limit(name)
                           ? "HSPICE uses the first one for a limit of a bin (deck `mdl_dup_keys`)"
                           : "HSPICE uses the last one (card kit deck `c_dup_key`, probed for "
                             "`vth0`; golden `ind_level_twice` for the `level` of an `L` card)";
    return "the card sets " + ticked(name) + " " + std::to_string(lines.size()) +
           " times (lines " + join(shown, ", ") + "): " + rule;
}

string set_again(string_view name, std::uint32_t line) {
    return "the card sets " + ticked(name) + " again, on line " + std::to_string(line) +
           ": HSPICE uses the last one (card kit deck `c_dup_key`, probed for `vth0`)";
}

string no_model(string_view path, const Element& e) {
    const string shown = ticked(path);
    const string kind(kind_name(e.kind, e.letter));
    if (is_rcl(e.kind)) {
        return shown + " has no model: a word after the nodes of a " + kind +
               " line is a model only when a `.model` card of that name is visible (golden "
               "`res_model`), and this line has none";
    }
    if (e.kind == ElemKind::Instance) {
        return shown + " is a subckt instance: an `X` line has no model card (resolve_element "
                       "gives its parameters)";
    }
    if (e.kind == ElemKind::Other) {
        return shown + " is an element of a type that the parser does not read: its model is "
                       "not known";
    }
    return shown + " is a " + kind + ": it has no model card";
}

// ----------------------------------------------------------- the element

// kNoSym for an element with none. An R, C or L word is a model only when a
// card of that name is visible (golden `res_model`).
Sym line_model(const Database& db, ElemAt at) {
    const Element& e = db.element(at);
    if (is_rcl(e.kind)) return read_rcl(db, at).model;
    const bool has_card =
        e.kind == ElemKind::Mosfet || e.kind == ElemKind::Diode || e.kind == ElemKind::Bjt;
    return has_card ? e.model : kNoSym;
}

// ------------------------------------------------------------- the card

std::vector<string> card_caveats(const Database& db, DefId def, const ModelDef& card) {
    const Def& d = db.def(def);
    const string name = ticked(db.name(card.name));
    std::vector<string> caveats{kScopeRule, kAsWritten};
    std::size_t in_first_run = 0;
    for (const ModelDef& other : d.models) {
        if (other.name == card.name && other.alter == 0) ++in_first_run;
    }
    if (in_first_run > 1) {
        caveats.push_back("HSPICE rejects this deck: " + name + " names more than one card in " +
                          ticked(def_name(db, def)) +
                          " (diagnostic `duplicate_model`); this answer uses the first");
    }
    for (const ModelDef& other : d.models) {
        if (other.name != card.name || other.alter == 0) continue;
        caveats.push_back("`.alter #" + std::to_string(other.alter) + "` at " +
                          loc_text(db, other.loc) + " defines the card " + name +
                          " again: this answer describes the first run");
    }
    if (d.has_if) {
        caveats.push_back(ticked(def_name(db, def)) +
                          " has an `.if` block: the query layer reads all its branches, so a card "
                          "of a branch that is not taken is seen too (diagnostic `if_block`)");
    }
    const double scalm = db.bin_options.scalm;
    if (scalm != 1.0) {
        caveats.push_back("`.option scalm` is " + short_number(scalm) +
                          ": HSPICE multiplies the geometric parameters of a card by it (the "
                          "limits in `selection` are multiplied); the values in `params` are as "
                          "written");
    }
    return caveats;
}

struct Entry {
    const CardParam* item = nullptr; // null: `missing`, asked for and not set
    string missing;
};

// With no names, every item; else, for each name (any case, each once), its
// items or a missing one.
std::vector<Entry> card_entries(const Database& db, View<CardParam> items,
                                const std::vector<string>& names) {
    std::vector<Entry> entries;
    std::unordered_set<string> seen;
    for (const string& name : names) {
        const string_view wanted = trim_end(trim_start(name));
        if (wanted.empty() || !seen.insert(ascii_lower(wanted)).second) continue;
        const std::size_t before = entries.size();
        Sym sym = kNoSym;
        if (db.names.find(wanted, sym)) {
            for (const CardParam& item : items) {
                if (item.name == sym) entries.push_back({&item, {}});
            }
        }
        if (entries.size() == before) entries.push_back({nullptr, string(wanted)});
    }
    if (!seen.empty()) return entries;
    for (const CardParam& item : items) entries.push_back({&item, {}});
    return entries;
}

struct CardItems {
    Resolver& resolver;
    const ModelDef& card;
    View<CardParam> items;
    std::size_t level; // where the items are evaluated
    std::size_t elem_level;
    struct Uses {
        std::size_t count = 0;
        const CardParam* last = nullptr;
    };
    std::unordered_map<std::uint32_t, Uses> uses; // by name

    CardItems(Resolver& resolver, const ModelDef& card, View<CardParam> items, std::size_t level,
              std::size_t elem_level)
        : resolver(resolver), card(card), items(items), level(level), elem_level(elem_level) {
        for (const CardParam& item : items) {
            Uses& use = uses[item.name.index];
            ++use.count;
            use.last = &item;
        }
    }

    // HSPICE uses the first item of a bin limit, the last of any other key
    // (deck `mdl_dup_keys`, card kit deck `c_dup_key`).
    Resolved resolve(const CardParam& item) {
        const Database& db = resolver.db();
        const string name(db.name(item.name));
        const ParamDef param = card_param(item, card);
        const Uses& use = uses[item.name.index];
        std::vector<string> caveats;
        if (use.count > 1) {
            std::vector<std::uint32_t> lines;
            for (const CardParam& other : items) {
                if (other.name == item.name) lines.push_back(other.line);
            }
            caveats.push_back(set_twice(name, lines));
        }
        if (is_limit(name)) add(caveats, below_caveats(param));

        // HSPICE rejects a statistical call in a card (card kit deck
        // `c_stat_direct`)
        Evaluated read = resolver.eval_param(param, level, Statistical::Rejected, Text::body());
        ChainStep step;
        step.kind = StepKind::ModelParam;
        step.scope = resolver.scope(level).path;
        step.name = name;
        step.text = param_shown(db, param);
        step.has_value = read.value.ok;
        step.value = read.value.number;
        step.has_loc = true;
        step.loc = loc_of(db, param.loc);
        add(read.frame.caveats, std::move(caveats));
        Resolved answer = resolver.answer(name, read.value, &step, read.frame);
        if (&item != use.last && !is_limit(name)) {
            answer.has_value = false;
            answer.unresolved = set_again(name, use.last->line);
        }
        return answer;
    }

    // For the names a bin limit reads that the element's level sees
    // otherwise (the known gap). Other items need none: HSPICE evaluates
    // them where the card is defined (card kit decks `c_top_card_local`,
    // `c_nested_*`, `c_dynamic_local`, `c_top_card_notop`).
    std::vector<string> below_caveats(const ParamDef& limit) {
        std::vector<string> caveats;
        for (const BoundBelow& found : bound_below(resolver, limit, level, elem_level)) {
            caveats.push_back(
                ticked(found.name) + " is also defined below the card, in " +
                ticked(found.scope) +
                " on this path: HSPICE evaluates the limits of a bin in the instance of the "
                "first MOSFET that looks at the bin (breadth-first), not where the bin is "
                "defined, so for that MOSFET this limit can differ (known gap, "
                "`scripts/hspice_kit/README.md`); this value is the one where the card is defined");
        }
        return caveats;
    }
};

bool fill_card(Resolver& resolver, const ModelDef& card, std::size_t level,
               const std::vector<string>& names, const Page& page, ModelParams& answer,
               QueryError& error) {
    const Database& db = resolver.db();
    const DefId def = resolver.scope(level).def;
    const View<CardParam> items = db.def(def).items_of(card);
    const std::vector<Entry> entries = card_entries(db, items, names);
    PageRange range;
    if (!page_range(entries.size(), page, range, error)) return false;
    answer.params = paged<Resolved>(range, page);
    CardItems card_items(resolver, card, items, level, resolver.last_level());
    for (std::size_t at = range.first; at < range.last; ++at) {
        const Entry& entry = entries[at];
        if (entry.item != nullptr) {
            answer.params.items.push_back(card_items.resolve(*entry.item));
        } else {
            Resolved missing;
            missing.name = entry.missing;
            missing.unresolved = not_set(entry.missing);
            answer.params.items.push_back(std::move(missing));
        }
    }
    answer.has_card = true;
    answer.card.name = string(db.name(card.name));
    answer.card.type = string(db.name(card.kind));
    answer.card.def = def_name(db, def);
    answer.card.scope = resolver.scope(level).path;
    answer.card.loc = loc_of(db, card.loc);
    answer.card.params_total = items.size();
    return true;
}

bool resolve_model_here(const Database& db, string_view path, const std::vector<string>& names,
                        const Page& page, ModelParams& answer, QueryError& error) {
    Walk walked;
    if (!dspf::walk_element(db, path, walked, error)) return false;
    const ElemAt at = walked.element();
    if (!at.is_set()) {
        return bad_argument(error, "the path is empty: it names the root, not an element");
    }
    const Element& e = db.element(at);
    const Sym model = line_model(db, at);
    if (model == kNoSym) return bad_argument(error, no_model(walked.path, e));

    answer = ModelParams{};
    answer.kind = string(kind_name(e.kind, e.letter));
    answer.model = string(db.name(model));
    answer.caveats = walked.caveats;
    add(answer.caveats, path_caveats(db, walked));
    add(answer.caveats, param_alter_caveats(db, walked));
    Resolver resolver(db, path_scopes(db, walked, LastLine::Holder));
    const std::size_t level = resolver.last_level();
    add(answer.caveats, path_m_caveats(resolver, level));

    CardChoice choice = e.kind == ElemKind::Mosfet
                            ? choose_bin(resolver, level, at, model)
                            : choose_card(resolver, level, at.holder, e, model);
    add(answer.caveats, std::move(choice.caveats));
    if (db.has_protected) answer.caveats.push_back(kProtected);
    answer.has_selection = choice.has_selection;
    answer.selection = std::move(choice.selection);
    if (choice.card == nullptr) {
        answer.unresolved = std::move(choice.why);
    } else {
        add(answer.caveats, card_caveats(db, resolver.scope(choice.level).def, *choice.card));
        if (!fill_card(resolver, *choice.card, choice.level, names, page, answer, error)) {
            return false;
        }
    }
    answer.path = std::move(walked.path);
    return true;
}

} // namespace

bool resolve_model(const Database& db, std::string_view path,
                   const std::vector<std::string>& names, const Page& page, ModelParams& answer,
                   QueryError& error) {
    return query_on_big_stack(
        [&] { return resolve_model_here(db, path, names, page, answer, error); }, error);
}

} // namespace spice::query::old
