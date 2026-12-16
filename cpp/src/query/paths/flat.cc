#include "query/paths/flat.h"

#include <algorithm>

#include "query/model.h"
#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

string_view trimmed(string_view text) { return trim_end(trim_start(text)); }

// Sets `names` to the names of `rest`, the part of a path after a cut,
// split at each `.`. False when one of them is empty.
bool names_after(string_view rest, std::vector<string_view>& names) {
    names.clear();
    for (std::size_t start = 0; start <= rest.size();) {
        const std::size_t dot = std::min(rest.find('.', start), rest.size());
        if (dot == start) return false;
        names.push_back(rest.substr(start, dot - start));
        start = dot + 1;
    }
    return true;
}

// The first `count` of `names` with `divider` between them
string joined(const std::vector<string_view>& names, std::size_t count, string_view divider) {
    string text;
    for (std::size_t k = 0; k < count; ++k) {
        if (k > 0) text += divider;
        text += names[k];
    }
    return text;
}

// Sets `walked` to the walk of the instance (or the root) that `at`
// names, and `flat` to the DSPF that flattens its definition. False when
// `at` names no instance, or no DSPF flattens it.
bool flattened_at(const Database& db, string_view at, Walk& walked, const Flattened*& flat) {
    QueryError ignored;
    if (!walk_literal(db, at, Want::Instance, walked, ignored)) return false;
    if (!at.empty() && walked.end != Walk::End::Instance) return false;
    flat = flattened(db, at.empty() ? walked.levels.front().def() : walked.end_instance.def());
    return flat != nullptr;
}

} // namespace

Flattened::Flattened(DefId def_, string file_, string divider_, NameSet parasitic_prefixes)
    : def(def_),
      file(std::move(file_)),
      divider(std::move(divider_)),
      parasitic_prefixes_(std::move(parasitic_prefixes)) {
    model_prefixes_.reset();
}

bool Flattened::has_prefix(const Database& db, string_view prefix) const {
    if (parasitic_prefixes_.has(prefix)) return true;
    const NameSet& of_model = model_prefixes_.get([&] {
        const Def& d = db.def(def);
        std::vector<Sym> names = d.pins;
        for (const Element& e : d.elements) names.push_back(e.name);
        std::sort(names.begin(), names.end());
        names.erase(std::unique(names.begin(), names.end()), names.end());
        NameSet prefixes;
        for (const Sym name : names) add_prefixes(db.name(name), divider, prefixes);
        return prefixes;
    });
    return of_model.has(prefix);
}

void add_prefixes(string_view name, string_view divider, NameSet& out) {
    auto add = [&](string_view from) {
        for (std::size_t at = from.find(divider); at != string_view::npos;
             at = from.find(divider, at + divider.size())) {
            out.add(from.substr(0, at + divider.size()));
        }
    };
    add(name);
    if (!name.empty()) add(name.substr(first_char(name).len));
}

const Flattened* flattened(const Database& db, DefId def) {
    for (const Flattened& flat : db.flattened) {
        if (flat.def == def) return &flat;
    }
    return nullptr;
}

std::vector<ScopeCut> scope_cuts(string_view full) {
    std::vector<ScopeCut> cuts;
    for (std::size_t dot = full.rfind('.'); dot != string_view::npos;
         dot = dot == 0 ? string_view::npos : full.rfind('.', dot - 1)) {
        cuts.push_back(dot == 0 ? ScopeCut{} : ScopeCut{full.substr(0, dot), dot + 1});
    }
    cuts.push_back(ScopeCut{});
    return cuts;
}

string with_device_letter(string_view names, string_view divider) {
    const std::size_t cut = names.rfind(divider);
    const string_view last = cut == string_view::npos ? names : names.substr(cut + divider.size());
    if (last.empty()) return {};
    return string(last.substr(0, first_char(last).len)) + string(names);
}

bool without_device_letter(string_view path, string_view divider, string_view& rest) {
    const std::size_t cut = path.rfind(divider);
    if (cut == string_view::npos) return false;
    const string_view last = path.substr(cut + divider.size());
    const char letter = ascii_lower(path[0]);
    const bool is_letter = letter >= 'a' && letter <= 'z';
    if (!is_letter || last.empty() || ascii_lower(last[0]) != letter) return false;
    rest = path.substr(1);
    return true;
}

string FlatScope::source() const {
    return "the DSPF " + ticked(file) + ", included as the netlist of " + ticked(def) +
           ", flattens the levels below " + instance_at(walk.path);
}

string FlatScope::caveat(string_view asked) const {
    return ticked(ascii_lower(trimmed(asked))) + " is no instance: " + source() +
           ", so the answer is in " + instance_at(walk.path) + " with the names that start with " +
           ticked(prefix) + " (not probed in HSPICE)";
}

bool flat_scope(const Database& db, string_view path, FlatScope& scope) {
    if (db.flattened.empty()) return false;
    const string_view full = trimmed(path);
    std::vector<string_view> names;
    for (const ScopeCut& cut : scope_cuts(full)) {
        const Flattened* flat = nullptr;
        if (!names_after(full.substr(cut.rest_at), names) ||
            !flattened_at(db, cut.at, scope.walk, flat)) {
            continue;
        }
        scope.prefix = ascii_lower(joined(names, names.size(), flat->divider) + flat->divider);
        if (!flat->has_prefix(db, scope.prefix)) continue;
        scope.file = flat->file;
        scope.def = def_name(db, flat->def);
        return true;
    }
    return false;
}

bool walk_flattened(const Database& db, string_view path, Want want, Walk& walked) {
    const string_view full = trimmed(path);
    std::vector<string_view> names;
    for (const ScopeCut& cut : scope_cuts(full)) {
        Walk above;
        const Flattened* flat = nullptr;
        if (!names_after(full.substr(cut.rest_at), names) ||
            !flattened_at(db, cut.at, above, flat)) {
            continue;
        }
        // the longest run of names first; each as written, then with its
        // device letter
        for (std::size_t run = names.size(); run > 0; --run) {
            const string as_written = joined(names, run, flat->divider);
            for (const string& name : {as_written, with_device_letter(as_written, flat->divider)}) {
                if (name.empty()) continue;
                string read = cut.at.empty() ? name : string(cut.at) + "." + name;
                for (std::size_t k = run; k < names.size(); ++k) read += "." + string(names[k]);
                QueryError ignored;
                if (!walk_literal(db, read, want, walked, ignored)) continue;
                walked.caveats.insert(
                    walked.caveats.begin(),
                    ticked(ascii_lower(full)) + " names no element as written: it is read as " +
                        ticked(walked.path) + ", because the DSPF " + ticked(flat->file) +
                        ", included as the netlist of " + ticked(def_name(db, flat->def)) +
                        ", flattens the levels below " + instance_at(ascii_lower(cut.at)) +
                        " into names joined by " + ticked(flat->divider) +
                        " (its `*|DIVIDER`; not probed in HSPICE)");
                return true;
            }
        }
    }
    return false;
}

} // namespace spice::query
