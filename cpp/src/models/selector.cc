#include "models/selector.h"

#include <cmath>
#include <utility>

#include "spice/levels.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// The first parameter `key` of the model card `model`, or null. (Of a
// parameter given twice, the first one counts.)
const KeyValue* model_param(const Item<Model>& model, string_view key) {
    for (const KeyValue& kv : model->params) {
        if (equals_ignore_case(model.text(kv.key), key)) return &kv;
    }
    return nullptr;
}

// What the bin `model` limits. False when it does not set the limits of
// its level: LMIN and LMAX, and WMIN and WMAX; at level 72 (a FinFET), LMIN
// and LMAX, and NFINMIN and NFINMAX, or WSHEETMIN and WSHEETMAX.
bool bin_across(const Item<Model>& model, Across& out) {
    auto sets = [&](string_view key) { return model_param(model, key) != nullptr; };
    const KeyValue* level = model_param(model, "level");
    bool finfet = level != nullptr && level->value.is_number() && level->value.as_number() == 72.0;
    if (!sets("lmin") || !sets("lmax")) return false;
    out.width = !finfet && sets("wmin") && sets("wmax");
    out.fins = finfet && sets("nfinmin") && sets("nfinmax");
    out.sheet = finfet && sets("wsheetmin") && sets("wsheetmax");
    return out.width || out.fins || out.sheet;
}

SelectError missing_limits(const Item<Model>& model) {
    SelectError error;
    error.kind = SelectError::Kind::MissingLimits;
    error.name.assign(model.text(model->name));
    return error;
}

// The ranges of the bin `model`, computed in `scope`. The lengths are
// times `scalm`.
bool compute_limits(const Item<Model>& model, const ParamScope& scope, double scalm, Limits& out,
                    SelectError& error) {
    Across across;
    if (!bin_across(model, across)) {
        error = missing_limits(model);
        return false;
    }
    auto limit = [&](const char* key, double factor, double& value) {
        const KeyValue* kv = model_param(model, key);
        EvalResult result = scope.eval(value_ref(*model.file, kv->value));
        if (!result.ok) {
            std::string what(key);
            for (char& c : what) c = static_cast<char>(c - ('a' - 'A')); // (`key` is letters)
            error = SelectError();
            error.kind = SelectError::Kind::Eval;
            error.name = what + " of model `" + std::string(model.text(model->name)) + "`";
            error.error = std::move(result.error);
            return false;
        }
        value = result.value * factor;
        return true;
    };
    auto range = [&](bool set, const char* min, const char* max, double factor, Range& r) {
        r.set = set;
        return !set || (limit(min, factor, r.min) && limit(max, factor, r.max));
    };
    return limit("lmin", scalm, out.lmin) && limit("lmax", scalm, out.lmax) &&
           range(across.width, "wmin", "wmax", scalm, out.width) &&
           range(across.fins, "nfinmin", "nfinmax", 1.0, out.fins) &&
           range(across.sheet, "wsheetmin", "wsheetmax", scalm, out.sheet);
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
        // (no other type serves an M line, and it hides nothing)
        ModelType type = (*model)->type;
        if (type != ModelType::Nmos && type != ModelType::Pmos) continue;
        std::string name = ascii_lower(model->text((*model)->name));
        std::size_t dot = name.find('.');
        if (dot == std::string::npos) {
            exact[name] = model;
            continue;
        }
        std::string base = name.substr(0, dot);
        std::string suffix = name.substr(dot + 1);
        if (base.empty() || suffix.empty() || suffix.find('.') != std::string::npos) continue;
        Bin bin;
        bin.model = model;
        Across across;
        bin.complete = bin_across(*model, across);
        bins[base].push_back(std::move(bin));
    }
}

Selector::Selector(const Level& top, const std::vector<const Level*>& active)
    : options_(model_options(top, active)) {}

// The models of the definition `level`
ModelIndex& Selector::index(const Level& level) {
    std::unique_ptr<ModelIndex>& known = index_[&level];
    if (!known) known = std::make_unique<ModelIndex>(models_of(level));
    return *known;
}

// The models of one level of a path: its definition with its active
// branches, in netlist order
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

// The ranges of `bin`, a bin of a level whose parameters are `scope`.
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

// The model named `name` for a transistor of size `size` on the instance
// path `path`: the nearest level that has a model or bins of the name. The
// ranges of a bin are computed at the level that defines it.
bool Selector::choose(string_view name, const Size& size, const InstancePath& path,
                      Selection& out, SelectError& error) {
    out.l = size.l;
    out.w = size.w;
    // (a bin divides W by a smaller NF, and the circuit has one finger)
    out.nf = std::fmax(size.nf, 1.0);
    std::string key = ascii_lower(name);
    std::size_t seen = 0;
    for (std::size_t k = path.size(); k-- > 0;) {
        ModelIndex& index = *path[k].models;
        auto exact = index.exact.find(key);
        if (exact != index.exact.end()) {
            out.model = exact->second;
            out.level = k;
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
            if (limits.hold(size, options_.wnflag)) {
                out.model = bin.model;
                out.level = k;
                return true;
            }
        }
        seen += bins.size();
    }
    error = SelectError();
    error.name.assign(name);
    if (seen == 0) {
        error.kind = SelectError::Kind::NoModel;
    } else {
        error.kind = SelectError::Kind::NoBin;
        error.l = size.l;
        error.w = size.w;
        error.count = seen;
    }
    return false;
}

MosLine Selector::read(const ElementLine& line, const InstancePath& path) const {
    // Whether a word names a model that the line can see: one of a level
    // of the path
    auto names_model = [&](const std::string& key) {
        for (const PathLevel& level : path) {
            if (level.models->names(key)) return true;
        }
        return false;
    };
    return MosLine(line, names_model);
}

bool Selector::select(const MosLine& mos, const InstancePath& path, Selection& out,
                      SelectError& error) {
    Size size;
    return mos.size(*path.back().scope, options_, size, error) &&
           choose(mos.model_name(), size, path, out, error) && mos.check(error);
}

} // namespace spice
