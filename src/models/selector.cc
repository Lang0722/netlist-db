#include "models/selector.h"

#include <algorithm>
#include <utility>

#include "spice/levels.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// Of a parameter given twice, the first counts (deck `bin_limit_twice`).
const KeyValue* model_param(const Item<Model>& model, string_view key) {
    for (const KeyValue& kv : model->params) {
        if (equals_ignore_case(model.text(kv.key), key)) return &kv;
    }
    return nullptr;
}

bool is_mosfet(const Item<Model>& model) {
    return model->type == ModelType::Nmos || model->type == ModelType::Pmos;
}

// The ranges of the card of a bin: LMIN, LMAX and WMIN, WMAX; at level 72 LMIN, LMAX
// and NFINMIN, NFINMAX or WSHEETMIN, WSHEETMAX. A bin of level 72 reads no
// WMIN and WMAX (decks `bin_level72_l_w`, `bin_level72_w_out`). The level is the first `level`
// of the card, as a plain number.
CardLimits card_limits(const Item<Model>& model) {
    const auto range = [&](string_view min, string_view max) {
        return CardLimits::Range{model_param(model, min), model_param(model, max)};
    };
    const KeyValue* level = model_param(model, "level");
    const bool finfet =
        level != nullptr && level->value.is_number() && level->value.as_number() == 72.0;
    CardLimits limits;
    limits.length = range("lmin", "lmax");
    if (finfet) {
        limits.fins = range("nfinmin", "nfinmax");
        limits.sheet = range("wsheetmin", "wsheetmax");
    } else {
        limits.width = range("wmin", "wmax");
    }
    return limits;
}

SelectError missing_limits(const Item<Model>& model) {
    SelectError error;
    error.kind = SelectError::Kind::MissingLimits;
    error.name.assign(model.text(model->name));
    return error;
}

// The ranges that `card` sets, of the complete bin `model`. The lengths are times `scalm`. The
// names are for the error.
bool compute_limits(const Item<Model>& model, const CardLimits& card, const ParamScope& scope,
                    double scalm, Limits& out, SelectError& error) {
    const auto limit = [&](const char* name, const KeyValue& kv, double factor, double& value) {
        EvalResult result = scope.eval(value_ref(*model.file, kv.value));
        if (!result.ok) {
            error = SelectError();
            error.kind = SelectError::Kind::Eval;
            error.name = std::string(name) + " of model `" +
                         std::string(model.text(model->name)) + "`";
            error.error = std::move(result.error);
            return false;
        }
        value = result.value * factor;
        return true;
    };
    const auto range = [&](const char* min, const char* max, const CardLimits::Range& written,
                           double factor, Range& r) {
        r.set = written.is_set();
        return !r.set || (limit(min, *written.min, factor, r.min) &&
                          limit(max, *written.max, factor, r.max));
    };
    return range("LMIN", "LMAX", card.length, scalm, out.length) &&
           range("WMIN", "WMAX", card.width, scalm, out.width) &&
           range("NFINMIN", "NFINMAX", card.fins, 1.0, out.fins) &&
           range("WSHEETMIN", "WSHEETMAX", card.sheet, scalm, out.sheet);
}

} // namespace

ModelIndex::ModelIndex(const std::vector<const Item<Model>*>& models) {
    for (const Item<Model>* model : models) {
        std::string name = ascii_lower(model->text((*model)->name));
        std::string_view base;
        if (is_mosfet(*model) && bin_base(name, base)) {
            Bin bin;
            bin.model = model;
            bin.card = card_limits(*model);
            bins[std::string(base)].push_back(std::move(bin));
        }
        cards[std::move(name)] = model;
    }
}

const Item<Model>* ModelIndex::mosfet(const std::string& key) const {
    const auto card = cards.find(key);
    const bool found = card != cards.end() && is_mosfet(*card->second) &&
                       key.find('.') == std::string::npos;
    return found ? card->second : nullptr;
}

Selector::Selector(const Level& top, const std::vector<const Level*>& active)
    : options_(model_options(top, active)) {}

void Selector::enter(PathLevel& level) {
    std::vector<const Level*> key{level.level};
    key.insert(key.end(), level.branches->begin(), level.branches->end());
    std::unique_ptr<ModelIndex>& known = indexes_[std::move(key)];
    if (!known) {
        known = std::make_unique<ModelIndex>(
            in_order(*level.level, *level.branches, &Level::models, &BlockPlace::models));
    }
    level.models = known.get();
}

bool Selector::bin_limits(Bin& bin, const ParamScope& scope, bool at_top, Limits& out,
                          SelectError& error) const {
    if (!at_top) return compute_limits(*bin.model, bin.card, scope, options_.scalm, out, error);
    if (!bin.known) {
        bin.known = true;
        SelectError why;
        if (!compute_limits(*bin.model, bin.card, scope, options_.scalm, bin.limits, why)) {
            bin.error = std::make_unique<SelectError>(std::move(why));
        }
    }
    if (bin.error) {
        error = *bin.error;
        return false;
    }
    out = bin.limits;
    return true;
}

// The nearest level that has a model or bins of `name`. The ranges of a
// bin are computed at the level that defines it.
bool Selector::choose(string_view name, const Size& size, const InstancePath& path,
                      Selection& out, SelectError& error) {
    out.l = size.l;
    out.w = size.w;
    // A bin divides W by a smaller NF, and the circuit has one finger.
    out.nf = std::fmax(size.nf, 1.0);
    std::string key = ascii_lower(name);
    std::size_t seen = 0;
    for (std::size_t k = path.size(); k-- > 0;) {
        ModelIndex& index = *path[k].models;
        if (const Item<Model>* card = index.mosfet(key)) {
            out.model = card;
            out.level = k;
            out.binned = false;
            out.bins_passed = seen;
            return true;
        }
        auto found = index.bins.find(key);
        if (found == index.bins.end()) continue;
        std::vector<Bin>& bins = found->second;
        for (const Bin& bin : bins) {
            if (!bin.card.are_complete()) {
                error = missing_limits(*bin.model);
                return false;
            }
        }
        // The first bin that holds the transistor. A bin before it whose
        // ranges cannot be computed makes the choice uncertain: an error.
        for (Bin& bin : bins) {
            Limits limits;
            if (!bin_limits(bin, *path[k].scope, k == 0, limits, error)) return false;
            if (limits.hold(size)) {
                out.model = bin.model;
                out.level = k;
                out.binned = true;
                out.bins_passed = seen;
                return true;
            }
            ++seen;
        }
    }
    error = SelectError();
    error.name.assign(name);
    if (seen == 0) {
        error.kind = SelectError::Kind::NoModel;
    } else {
        error.kind = SelectError::Kind::NoBin;
        error.l = size.l;
        error.w = size.w;
        error.bin_w = size.bin_w;
        error.count = seen;
    }
    return false;
}

bool Selector::names_model(const InstancePath& path, const std::string& key) {
    return std::any_of(path.begin(), path.end(), [&](const PathLevel& level) {
        return level.models->mosfet(key) != nullptr || level.models->bins.count(key) != 0;
    });
}

MosLine Selector::read(const ElementLine& line, const InstancePath& path) const {
    return MosLine(line, [&](const std::string& key) { return names_model(path, key); });
}

bool Selector::select(const MosLine& mos, const InstancePath& path, Selection& out,
                      SelectError& error) {
    Size size;
    return mos.size(*path.back().scope, options_, size, error) &&
           choose(mos.model_name(), size, path, out, error) && mos.check(error);
}

std::vector<BinRange> Selector::ranges(const MosLine& mos, const InstancePath& path,
                                       const Selection& selection) const {
    std::vector<BinRange> out;
    Size size;
    Limits limits;
    SelectError error;
    bool known = selection.binned && mos.size(*path.back().scope, options_, size, error) &&
                 compute_limits(*selection.model, card_limits(*selection.model),
                                *path[selection.level].scope, options_.scalm, limits, error);
    if (!known) return out;
    out.push_back(BinRange{"l", size.l, limits.length.min, limits.length.max});
    auto add = [&](std::string_view name, double value, const Range& range) {
        if (range.set) out.push_back(BinRange{name, value, range.min, range.max});
    };
    add("w", size.bin_w, limits.width);
    add("nfin", size.nfin, limits.fins);
    add("wsheet", size.wsheet, limits.sheet);
    return out;
}

} // namespace spice
