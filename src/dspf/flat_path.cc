#include "dspf/flat_path.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "dspf/files.h"
#include "text/chars.h"

namespace spice::dspf {

namespace {

using std::string_view;

// Where a path can leave the instances for the names that a DSPF flattens:
// `at` the instance path before a `.`, the deepest first, then the root
struct Cut {
    string_view at;
    std::size_t rest_at = 0;
};

std::vector<Cut> cuts_of(string_view full) {
    std::vector<Cut> cuts;
    for (std::size_t dot = full.rfind('.'); dot != string_view::npos && dot > 0;
         dot = full.rfind('.', dot - 1)) {
        cuts.push_back(Cut{full.substr(0, dot), dot + 1});
    }
    cuts.push_back(Cut{});
    return cuts;
}

// Splits `rest` at each `.`; false when a name is empty
bool names_after(string_view rest, std::vector<string_view>& names) {
    names.clear();
    for (std::size_t start = 0; start <= rest.size();) {
        std::size_t dot = std::min(rest.find('.', start), rest.size());
        if (dot == start) return false;
        names.push_back(rest.substr(start, dot - start));
        start = dot + 1;
    }
    return true;
}

std::string joined(const std::vector<string_view>& names, std::size_t count, string_view divider) {
    std::string text;
    for (std::size_t k = 0; k < count; ++k) {
        if (k > 0) text += divider;
        text += names[k];
    }
    return text;
}

// A device below X instances is written with its element letter in front
// (`MXB0/XI0/MN1` for `MN1` of `XB0/XI0`). Empty when the last name is empty.
std::string with_element_letter(string_view names, string_view divider) {
    std::size_t cut = names.rfind(divider);
    string_view last = cut == string_view::npos ? names : names.substr(cut + divider.size());
    if (last.empty()) return {};
    return std::string(last.substr(0, first_char(last).len)) + std::string(names);
}

// The instance that `path` names (the root when it is empty), and its definition
bool instance_at(PathFinder& paths, const SubcktDef* root, string_view path, FoundPath& found,
                 const SubcktDef*& def) {
    PathError ignored;
    if (!paths.find_trimmed(root, path, PathWant::Instance, found, ignored)) return false;
    if (!path.empty() && !found.makes_instance) return false;
    def = path.empty() ? root : found.binds_to;
    return true;
}

// The readings 1 and 2
bool by_flattened_names(PathFinder& paths, DspfFiles& files, const SubcktDef* root,
                        string_view full, PathWant want, FoundPath& found) {
    std::vector<string_view> names;
    for (const Cut& cut : cuts_of(full)) {
        FoundPath above;
        const SubcktDef* def = nullptr;
        if (!names_after(full.substr(cut.rest_at), names)) continue;
        if (!instance_at(paths, root, cut.at, above, def)) continue;
        const std::vector<const IncludedDspf*> dspfs = files.included_in(def);
        if (dspfs.empty()) continue;
        const std::string& divider = dspfs.front()->chars().divider;
        for (std::size_t run = names.size(); run > 0; --run) {
            const std::string as_written = joined(names, run, divider);
            for (const std::string& name : {as_written, with_element_letter(as_written, divider)}) {
                if (name.empty()) continue;
                std::string read = cut.at.empty() ? name : std::string(cut.at) + "." + name;
                for (std::size_t k = run; k < names.size(); ++k) read.append(".").append(names[k]);
                PathError ignored;
                if (!paths.find_trimmed(root, read, want, found, ignored)) continue;
                found.flat = {FlatReading::Kind::Element, dspfs.front(), cut.rest_at, ""};
                return true;
            }
        }
        if (want != PathWant::Instance) continue;
        std::string prefix = ascii_lower(joined(names, names.size(), divider) + divider);
        if (const IncludedDspf* flat = files.flattening(def, prefix)) {
            found = std::move(above);
            found.flat = {FlatReading::Kind::Names, flat, cut.rest_at, std::move(prefix)};
            return true;
        }
    }
    return false;
}

// The reading 3. `error` is that of the path as written; it changes when a
// DSPF has more to say.
bool parasitic_line(PathFinder& paths, DspfFiles& files, const SubcktDef* root, string_view full,
                    FoundPath& found, PathError& error) {
    FoundPath above;
    const SubcktDef* def = nullptr;
    std::size_t rest_at = 0;
    for (const Cut& cut : cuts_of(full)) { // (the last one is the root)
        rest_at = cut.rest_at;
        if (instance_at(paths, root, cut.at, above, def)) break;
    }
    const std::vector<const IncludedDspf*> dspfs = files.included_in(def);
    if (dspfs.empty()) return false;

    auto stop = [&](PathError::Kind kind, const IncludedDspf* dspf) {
        error = PathError{};
        error.kind = kind;
        error.at = rest_at;
        error.def = def;
        error.dspf = dspf;
    };
    const string_view rest = full.substr(rest_at);
    const string_view first = rest.substr(0, rest.find('.'));
    for (string_view name : {rest, first}) {
        const IncludedDspf* holder = nullptr;
        const ParasiticLine* line = nullptr;
        ReadError read;
        if (!files.parasitic_named(def, name, holder, line, read)) {
            stop(PathError::Kind::DspfUnreadable, dspfs.front());
            error.read_error = read.text();
            error.changed = read.changed;
            return false;
        }
        if (line == nullptr) continue;
        if (name.size() < rest.size()) {
            stop(PathError::Kind::ParasiticNotInstance, holder);
            error.parasitic = line;
            return false;
        }
        found = std::move(above);
        found.parasitic = line;
        found.flat = {FlatReading::Kind::Parasitic, holder, rest_at, ""};
        return true;
    }
    if (error.kind == PathError::Kind::NoSuchName && error.def == def) error.dspf = dspfs.front();
    return false;
}

} // namespace

bool find_path(PathFinder& paths, DspfFiles& files, const SubcktDef* root, string_view path,
               PathWant want, FoundPath& found, PathError& error) {
    if (paths.find(root, path, want, found, error)) return true;
    const bool readable = error.kind != PathError::Kind::EndsWithDot &&
                          error.kind != PathError::Kind::TooManyReadings;
    if (!readable || files.included().empty()) return false;
    const string_view full = trim(path);
    return by_flattened_names(paths, files, root, full, want, found) ||
           parasitic_line(paths, files, root, full, found, error);
}

} // namespace spice::dspf
