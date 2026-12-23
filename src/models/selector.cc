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

// The ranges that the card of a bin sets, with no values. False when it lacks
// the limits of its level: LMIN, LMAX and WMIN, WMAX; at level 72 LMIN, LMAX
// and NFINMIN, NFINMAX or WSHEETMIN, WSHEETMAX. A bin of level 72 reads no
// WMIN and WMAX (decks `bin_level72_l_w`, `bin_level72_w_out`). The level is the first `level`
// of the card, as a plain number.
bool bin_ranges(const Item<Model>& model, Limits& out) {
    auto sets = [&](string_view min, string_view max) {
        return model_param(model, min) != nullptr && model_param(model, max) != nullptr;
    };
    const KeyValue* level = model_param(model, "level");
    bool finfet = level != nullptr && level->value.is_number() && level->value.as_number() == 72.0;
    out.width.set = !finfet && sets("wmin", "wmax");
    out.fins.set = finfet && sets("nfinmin", "nfinmax");
    out.sheet.set = finfet && sets("wsheetmin", "wsheetmax");
    return sets("lmin", "lmax") && (out.width.set || out.fins.set || out.sheet.set);
}

SelectError missing_limits(const Item<Model>& model) {
    SelectError error;
    error.kind = SelectError::Kind::MissingLimits;
    error.name.assign(model.text(model->name));
    return error;
}

// The ranges of a complete bin. The lengths are times `scalm`. The keys are in
// upper case for the error.
bool compute_limits(const Item<Model>& model, const ParamScope& scope, double scalm, Limits& out,
                    SelectError& error) {
    bin_ranges(model, out);
    auto limit = [&](const char* key, double factor, double& value) {
        const KeyValue* kv = model_param(model, key);
        EvalResult result = scope.eval(value_ref(*model.file, kv->value));
        if (!result.ok) {
            std::string name(model.text(model->name));
            error = SelectError();
            error.kind = SelectError::Kind::Eval;
            error.name = std::string(key) + " of model `" + name + "`";
            error.error = std::move(result.error);
            return false;
        }
        value = result.value * factor;
        return true;
    };
    auto range = [&](const char* min, const char* max, double factor, Range& r) {
        return !r.set || (limit(min, factor, r.min) && limit(max, factor, r.max));
    };
    return limit("LMIN", scalm, out.lmin) && limit("LMAX", scalm, out.lmax) &&
           range("WMIN", "WMAX", scalm, out.width) &&
           range("NFINMIN", "NFINMAX", 1.0, out.fins) &&
           range("WSHEETMIN", "WSHEETMAX", scalm, out.sheet);
}

std::vector<const Item<Model>*> models_of(const Level& level) {
    std::vector<const Item<Model>*> models;
    models.reserve(level.models.size());
    for (const Item<Model>& model : level.models) models.push_back(&model);
    return models;
}

} // namespace

ModelIndex::ModelIndex(const std::vector<const Item<Model>*>& models) {
    for (const Item<Model>* model : models) {
        // No other type serves an M line, and it hides nothing.
        ModelType type = (*model)->type;
        if (type != ModelType::Nmos && type != ModelType::Pmos) continue;
        std::string name = ascii_lower(model->text((*model)->name));
        if (name.find('.') == std::string::npos) {
            exact[name] = model;
            continue;
        }
        std::string_view base_name;
        if (!bin_base(name, base_name)) continue;
        std::string base(base_name);
        Bin bin;
        bin.model = model;
        bin.complete = bin_ranges(*model, bin.limits);
        bins[base].push_back(std::move(bin));
    }
}

Selector::Selector(const Level& top, const std::vector<const Level*>& active)
    : options_(model_options(top, active)) {}

ModelIndex& Selector::index(const Level& level) {
    std::unique_ptr<ModelIndex>& known = index_[&level];
    if (!known) known = std::make_unique<ModelIndex>(models_of(level));
    return *known;
}

// A definition with its active branches, in netlist order.
ModelIndex& Selector::level_index(const PathLevel& level) {
    if (level.branches->empty()) return index(*level.level);
    std::vector<const Level*> key{level.level};
    key.insert(key.end(), level.branches->begin(), level.branches->end());
    std::unique_ptr<ModelIndex>& known = merged_[key];
    if (!known) {
        known = std::make_unique<ModelIndex>(
            in_order(*level.level, *level.branches, &Level::models, &BlockPlace::models));
    }
    return *known;
}

bool Selector::bin_limits(Bin& bin, const ParamScope& scope, bool at_top, Limits& out,
                          SelectError& error) const {
    if (!at_top) return compute_limits(*bin.model, scope, options_.scalm, out, error);
    if (!bin.known) {
        bin.known = true;
        SelectError why;
        if (!compute_limits(*bin.model, scope, options_.scalm, bin.limits, why)) {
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
        auto exact = index.exact.find(key);
        if (exact != index.exact.end()) {
            out.model = exact->second;
            out.level = k;
            out.binned = false;
            out.bins_passed = seen;
            return true;
        }
        auto found = index.bins.find(key);
        if (found == index.bins.end()) continue;
        std::vector<Bin>& bins = found->second;
        for (const Bin& bin : bins) {
            if (!bin.complete) {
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
    return std::any_of(path.begin(), path.end(),
                       [&](const PathLevel& level) { return level.models->names(key); });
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
                 compute_limits(*selection.model, *path[selection.level].scope, options_.scalm,
                                limits, error);
    if (!known) return out;
    out.push_back(BinRange{"l", size.l, limits.lmin, limits.lmax});
    auto add = [&](std::string_view name, double value, const Range& range) {
        if (range.set) out.push_back(BinRange{name, value, range.min, range.max});
    };
    add("w", size.bin_w, limits.width);
    add("nfin", size.nfin, limits.fins);
    add("wsheet", size.wsheet, limits.sheet);
    return out;
}

} // namespace spice
