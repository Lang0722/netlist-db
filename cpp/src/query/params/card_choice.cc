#include "query/params/card_choice.h"

#include <cmath>
#include <string_view>

#include "models/bin_rules.h"
#include "query/expr/parse.h"
#include "query/params/format.h"
#include "query/params/reasons.h"
#include "query/rcl.h"
#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

// `key` (lower-case letters) in upper case, as a reason names a parameter
string upper(string_view key) {
    string out(key);
    for (char& c : out) c = static_cast<char>(c - ('a' - 'A'));
    return out;
}

// The reason of a bin without its limits
string missing_limits(string_view card) {
    return "model `" + string(card) +
           "` has a `.` in its name: it must set LMIN, LMAX, WMIN and WMAX (at level 72: LMIN, "
           "LMAX, and NFINMIN and NFINMAX, or WSHEETMIN and WSHEETMAX), and HSPICE stops at a bin "
           "without them";
}

// The card `name` of the first run in `def`, or null
const ModelDef* first_run_card(const Def& def, Sym name) {
    for (const ModelDef& card : def.models) {
        if (card.name == name && card.alter == 0) return &card;
    }
    return nullptr;
}

// Whether `card` can serve an M line: an NMOS or PMOS card of the first
// run. A card of another type hides nothing (decks `mt_*`,
// `mdl_diode_on_m`).
bool is_mos_card(const Database& db, const ModelDef& card) {
    const string_view type = db.name(card.kind);
    return card.alter == 0 &&
           (equals_ignore_case(type, "nmos") || equals_ignore_case(type, "pmos"));
}

// Whether `card` is the name of a bin of `base` (any letter case):
// `base.suffix`
bool is_bin_of(string_view card, string_view base) {
    string_view card_base;
    return bin_base(card, card_base) && equals_ignore_case(card_base, base);
}

// The first item `key` of the card `card` of `def`, or null
const CardParam* first_item(const Database& db, const Def& def, const ModelDef& card,
                            string_view key) {
    Sym sym = kNoSym;
    if (!db.names.find(key, sym)) return nullptr;
    for (const CardParam& item : def.items_of(card)) {
        if (item.name == sym) return &item;
    }
    return nullptr;
}

// Whether the value of `item`, an item of `card`, is a number as written,
// not one in quotes: `number` is the number
bool is_plain_number(const Database& db, const ModelDef& card, const CardParam& item,
                     double& number) {
    if (std::isnan(item.num)) return false;
    const string& text = db.files[card.loc.file].text;
    if (item.start < item.end && item.start > 0 && text[item.start - 1] == '\'') return false;
    number = item.num;
    return true;
}

// What the bin `card` of `def` limits besides the length. False when it
// does not set the limits of its level (`across_of`); level 72 is the
// first `level` of the card, a plain number.
bool bin_across(const Database& db, const Def& def, const ModelDef& card, Across& across) {
    const CardParam* level = first_item(db, def, card, "level");
    double number = 0;
    const bool finfet =
        level != nullptr && is_plain_number(db, card, *level, number) && number == 72.0;
    auto sets = [&](string_view key) { return first_item(db, def, card, key) != nullptr; };
    return across_of(sets, finfet, across);
}

// ------------------------------------------------------------- the size

// The size of the MOSFET `at`, evaluated at its level `level`, as the
// model selector reads it (models/mos_line.h): L and W (else `.option
// defl`, `defw`) times `.option scale`, NF, WNFLAG, NFIN, WSHEET. L, W and
// NF go to `seen` as they are computed. False, with `why`, for a value
// that cannot be computed and for a size that HSPICE stops at (L <= 0,
// W < 0, NF < 0, M <= 0: decks `m_l_neg`, `m_l_zero`, `m_w_neg`,
// `m_nf_neg`, `m_m_zero`).
bool mos_size(Resolver& resolver, std::size_t level, ElemAt at, Size& size, BinChoice& seen,
              string& why) {
    const Database& db = resolver.db();
    const BinOptions& options = db.bin_options;
    const Def& holder = db.def(at.holder);
    const View<ParamDef> params = holder.params_of(holder.elements[at.elem]);
    // The value of the parameter `key` of the line, when it has one
    // (`found`)
    auto read = [&](string_view key, bool& found, double& value) {
        found = false;
        Sym sym = kNoSym;
        if (!db.names.find(key, sym)) return true;
        const ParamDef* param = nullptr;
        for (const ParamDef& p : params) {
            if (p.name == sym) param = &p; // the last one wins
        }
        if (param == nullptr) return true;
        const Outcome got =
            resolver.eval_param(*param, level, Statistical::Rejected, Text::body()).value;
        if (!got.ok || !std::isfinite(got.number)) {
            why = upper(key) + ": " + (got.ok ? reasons::kOutOfRange : got.fail.why);
            return false;
        }
        found = true;
        value = got.number;
        return true;
    };

    bool found = false;
    double v = 0;
    if (!read("l", found, v)) return false;
    size.l = (found ? v : options.defl) * options.scale;
    seen.has_l = true;
    seen.l = size.l;
    if (!read("w", found, v)) return false;
    size.w = (found ? v : options.defw) * options.scale;
    seen.has_w = true;
    seen.w = size.w;
    if (!read("nf", found, v)) return false;
    size.nf = found ? v : 1.0;
    seen.has_nf = true;
    seen.nf = size.nf;
    if (!read("wnflag", found, v)) return false;
    size.has_wnflag = found;
    size.wnflag = found && v != 0.0;
    if (!read("nfin", found, v)) return false;
    size.nfin = found ? v : 1.0;
    if (!read("wsheet", found, v)) return false;
    size.wsheet = (found ? v : 0.0) * options.scale;

    BadSize bad;
    bool stops = size.is_bad(bad);
    if (!stops) {
        if (!read("m", found, v)) return false;
        stops = found && is_bad_multiplier(v, bad);
    }
    if (!stops) return true;
    why = string(bad.what) + "=" + short_number(bad.value) + ": HSPICE stops at this size";
    return false;
}

// ------------------------------------------------------------- the bins

// The ranges of the bin `card` of `def`, which limits `across`, evaluated
// at the level `level`: each limit is the first item of its key (deck
// `mdl_dup_keys`), times `.option scalm` but for the fin counts. False,
// with `why`, when a limit has no value.
bool bin_limits(Resolver& resolver, std::size_t level, const Def& def, const ModelDef& card,
                const Across& across, Limits& limits, string& why) {
    const Database& db = resolver.db();
    const double scalm = db.bin_options.scalm;
    auto limit = [&](string_view key, double factor, double& value) {
        // (`across` says that the card sets the key)
        const ParamDef item = card_param(*first_item(db, def, card, key), card);
        const Outcome got =
            resolver.eval_param(item, level, Statistical::Allowed, Text::body()).value;
        if (!got.ok || !std::isfinite(got.number)) {
            why = upper(key) + " of model `" + string(db.name(card.name)) +
                  "`: " + (got.ok ? reasons::kOutOfRange : got.fail.why);
            return false;
        }
        value = got.number * factor;
        return true;
    };
    auto range = [&](bool set, string_view min, string_view max, double factor, Range& r) {
        r.set = set;
        return !set || (limit(min, factor, r.min) && limit(max, factor, r.max));
    };
    return limit("lmin", scalm, limits.lmin) && limit("lmax", scalm, limits.lmax) &&
           range(across.width, "wmin", "wmax", scalm, limits.width) &&
           range(across.fins, "nfinmin", "nfinmax", 1.0, limits.fins) &&
           range(across.sheet, "wsheetmin", "wsheetmax", scalm, limits.sheet);
}

// The ranges of `limits` with the sizes of `size` that they compare, for
// an answer that says why the bin holds the MOSFET
std::vector<BinRange> compared_ranges(const Limits& limits, const Size& size, bool per_finger) {
    std::vector<BinRange> ranges;
    ranges.push_back({"l", size.l, limits.lmin, limits.lmax});
    auto add = [&](const char* name, double value, const Range& range) {
        if (range.set) ranges.push_back({name, value, range.min, range.max});
    };
    add("w", size.bin_width(per_finger), limits.width);
    add("nfin", size.nfin, limits.fins);
    add("wsheet", size.wsheet, limits.sheet);
    return ranges;
}

// The caveat of the known gap, when the limits of the bins `bins` of
// `def`, at the level `level` above the level `mos_level` of the MOSFET,
// read a name that the level of the MOSFET sees otherwise. Adds it to
// `caveats`.
void limits_below(Resolver& resolver, std::size_t level, std::size_t mos_level, const Def& def,
                  const std::vector<const ModelDef*>& bins, std::vector<string>& caveats) {
    if (level >= mos_level) return;
    const Database& db = resolver.db();
    std::vector<BoundBelow> names;
    for (const ModelDef* bin : bins) {
        for (const CardParam& item : def.items_of(*bin)) {
            if (!is_limit(db.name(item.name))) continue;
            const ParamDef limit = card_param(item, *bin);
            for (BoundBelow& found : bound_below(resolver, limit, level, mos_level)) {
                bool is_new = true;
                for (const BoundBelow& name : names) is_new = is_new && name.name != found.name;
                if (is_new) names.push_back(std::move(found));
            }
        }
    }
    if (names.empty()) return;
    string more;
    if (names.size() > 1) more = " (and " + std::to_string(names.size() - 1) + " more names)";
    caveats.push_back(
        "the limits of the bins read `" + names[0].name + "`" + more +
        ", which a level below the bins also defines (`" + names[0].scope +
        "` on this path): HSPICE evaluates the limits of a bin in the instance of the first "
        "MOSFET that looks at the bin (breadth-first), so for that MOSFET its choice can differ "
        "(known gap, `scripts/hspice_kit/README.md`); this choice uses the limits where the bins "
        "are defined, as the model selector does");
}

// Why no card of the model name `name` holds a MOSFET of size `size`,
// after `seen` bins
string no_card(const Database& db, string_view name, std::size_t seen, const Size& size) {
    const string shown(name);
    if (seen == 0) {
        return "no NMOS or PMOS card `" + shown + "`, nor bins `" + shown +
               ".N`, on the instance path of the MOSFET";
    }
    string why = "none of the " + std::to_string(seen) + " bins `" + shown + ".N` holds L=" +
                 short_number(size.l) + ", W=" + short_number(size.w);
    if (size.per_finger(db.bin_options.wnflag) && size.nf > 0.0 && size.nf != 1.0) {
        why += " (the bins compare W/NF = " + short_number(size.w / size.nf) + ")";
    }
    return why;
}

// The card of a MOSFET of size `size` whose model name is `model`, at the
// level `mos_level` of the path of `resolver` (see `choose_bin`), in
// `choice`: the card, or why there is none, the bins passed, the ranges
// and the caveats of the known gap.
void find_bin(Resolver& resolver, std::size_t mos_level, Sym model, const Size& size,
              CardChoice& choice) {
    const Database& db = resolver.db();
    const bool per_finger = db.bin_options.wnflag;
    const string_view name = db.name(model);
    BinChoice& selection = choice.selection;
    if (name.find('.') != string_view::npos) {
        choice.why = "`" + string(name) +
                     "` has a `.`: a MOSFET line cannot name a bin, so HSPICE finds no model of "
                     "that name (deck `q_bin_direct_in` of `scripts/hspice_kit`)";
        return;
    }
    for (std::size_t level = mos_level + 1; level-- > 0;) {
        const Def& def = db.def(resolver.scope(level).def);
        std::vector<const ModelDef*> bins;
        for (const ModelDef& card : def.models) {
            if (!is_mos_card(db, card)) continue;
            if (card.name == model) {
                choice.card = &card;
                choice.level = level;
                selection.by = "exact";
                return;
            }
            if (is_bin_of(db.name(card.name), name)) bins.push_back(&card);
        }
        std::vector<Across> acrosses(bins.size());
        for (std::size_t n = 0; n < bins.size(); ++n) {
            if (bin_across(db, def, *bins[n], acrosses[n])) continue;
            choice.why = missing_limits(db.name(bins[n]->name));
            return;
        }
        for (std::size_t n = 0; n < bins.size(); ++n) {
            Limits limits;
            const bool has_limits =
                bin_limits(resolver, level, def, *bins[n], acrosses[n], limits, choice.why);
            if (has_limits && !limits.hold(size, per_finger)) continue;
            selection.bins_passed += n;
            if (!has_limits) return;
            bins.resize(n + 1);
            limits_below(resolver, level, mos_level, def, bins, choice.caveats);
            choice.card = bins[n];
            choice.level = level;
            selection.by = "bin";
            selection.ranges = compared_ranges(limits, size, per_finger);
            return;
        }
        limits_below(resolver, level, mos_level, def, bins, choice.caveats);
        selection.bins_passed += bins.size();
    }
    choice.why = no_card(db, name, selection.bins_passed, size);
}

} // namespace

CardChoice choose_card(const Resolver& resolver, std::size_t level, DefId holder,
                       const Element& e, Sym model) {
    const Database& db = resolver.db();
    const string name(db.name(model));
    CardChoice choice;
    for (std::size_t at = level + 1; at-- > 0;) {
        choice.card = first_run_card(db.def(resolver.scope(at).def), model);
        if (choice.card == nullptr) continue;
        choice.level = at;
        break;
    }
    if (choice.card == nullptr) {
        choice.why = "no `.model " + name + "` card is on the instance path of the element";
        return choice;
    }
    // The card that the definition of the line sees. For an R line HSPICE
    // takes the one on the instance path (card kit deck `c_r_dynamic`).
    const ModelDef* seen = visible_model(db, holder, model);
    if (e.kind != ElemKind::Resistor && seen != nullptr && seen != choice.card) {
        choice.caveats.push_back(
            "the card is looked up along the instance path, as HSPICE looks up the card of a "
            "MOSFET (deck `q_model_dynamic` of `scripts/hspice_kit`); for a " +
            string(kind_name(e.kind, e.letter)) + " this was not probed, and the card `" + name +
            "` that the definition of the line sees is the one at " + loc_text(db, seen->loc));
    }
    return choice;
}

CardChoice choose_bin(Resolver& resolver, std::size_t level, ElemAt at, Sym model) {
    CardChoice choice;
    choice.has_selection = true;
    Size size;
    if (mos_size(resolver, level, at, size, choice.selection, choice.why)) {
        find_bin(resolver, level, model, size, choice);
    }
    return choice;
}

std::vector<BoundBelow> bound_below(Resolver& resolver, const ParamDef& p, std::size_t at,
                                    std::size_t below) {
    const Database& db = resolver.db();
    std::vector<BoundBelow> names;
    if (at >= below || p.has_num || !p.has_text) return names;
    Expr expr;
    ExprError error;
    if (!parse_expr(span_text(db, p.text), expr, error)) return names;
    for (const string& name : free_names(expr)) {
        Sym sym = kNoSym;
        if (!db.names.find(name, sym)) continue;
        const Candidate seen_below = resolver.find(below, sym);
        if (seen_below.param == nullptr) continue;
        if (resolver.find(at, sym).param == seen_below.param) continue;
        names.push_back({string(db.name(sym)), resolver.scope(seen_below.level).path});
    }
    return names;
}

} // namespace spice::query
