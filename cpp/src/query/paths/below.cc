#include "query/paths/below.h"

#include <utility>

#include "query/model.h"
#include "text/chars.h"

namespace spice::query {

using std::string_view;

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

PathsBelow::PathsBelow(const Database& db, BindScope scope, std::string divider)
    : db_(db), divider_(std::move(divider)) {
    levels_.push_back(Below{std::move(scope), ""});
}

void PathsBelow::keep(string_view prefix, const Known& known) {
    const Sym sym = prefixes_.intern(prefix);
    if (sym.index >= known_.size()) known_.resize(sym.index + 1);
    known_[sym.index] = known;
}

bool PathsBelow::instance(string_view path, std::uint32_t& id, BelowMiss& miss) {
    id = 0;
    if (path.empty()) return true;
    auto known = [&](string_view prefix, Known& found) {
        Sym sym;
        if (!prefixes_.find(prefix, sym)) return false;
        found = known_[sym.index];
        return true;
    };
    Known seen;
    if (known(path, seen)) {
        id = seen.id;
        miss = seen.miss;
        return seen.found;
    }
    // the ends of the prefixes of the path; the path itself is the last
    std::vector<std::size_t> ends;
    for (std::size_t cut = path.find(divider_); cut != string_view::npos;
         cut = path.find(divider_, cut + divider_.size())) {
        ends.push_back(cut);
    }
    ends.push_back(path.size());
    // the walk starts after the longest prefix resolved before
    std::size_t next = 0;
    for (std::size_t k = ends.size() - 1; k-- > 0;) {
        if (!known(path.substr(0, ends[k]), seen)) continue;
        if (!seen.found) {
            keep(path, seen);
            miss = seen.miss;
            return false;
        }
        id = seen.id;
        next = k + 1;
        break;
    }
    std::size_t from = next == 0 ? 0 : ends[next - 1] + divider_.size();
    for (; next < ends.size(); ++next) {
        const std::size_t end = ends[next];
        Known made;
        made.found = step(id, path.substr(from, end - from), from, made.id, made.miss);
        keep(path.substr(0, end), made);
        if (!made.found) {
            miss = made.miss;
            return false;
        }
        id = made.id;
        from = end + divider_.size();
    }
    return true;
}

bool PathsBelow::element(string_view path, BelowElement& found, BelowMiss& miss) {
    const std::size_t cut = path.rfind(divider_);
    const string_view above = cut == string_view::npos ? string_view() : path.substr(0, cut);
    const std::size_t start = cut == string_view::npos ? 0 : cut + divider_.size();
    if (!instance(above, found.at, miss)) return false;
    found.elem = element_named(db_, levels_[found.at].scope.def, path.substr(start));
    if (found.elem != kNoElem) return true;
    miss = BelowMiss{start, path.size(), found.at, BelowMiss::Why::NoElement, kNoElem};
    return false;
}

// Sets `made` to the instance that the X line `name` (at `start` in the
// path) of the instance `at` makes.
bool PathsBelow::step(std::uint32_t at, string_view name, std::size_t start, std::uint32_t& made,
                      BelowMiss& miss) {
    const BindScope& parent = levels_[at].scope;
    miss = BelowMiss{start, start + name.size(), at, BelowMiss::Why::NoElement, kNoElem};
    miss.elem = element_named(db_, parent.def, name);
    if (miss.elem == kNoElem) return false;
    const Element& e = db_.def(parent.def).elements[miss.elem];
    if (e.kind != ElemKind::Instance) {
        miss.why = BelowMiss::Why::NotInstance;
        return false;
    }
    const DefId target =
        e.callee != kNoSym ? bind_in(db_, parent.def, parent.context, e.callee) : kNoDef;
    if (target == kNoDef) {
        miss.why = BelowMiss::Why::Unbound;
        return false;
    }
    Below below;
    below.scope = child_scope(db_, parent, target);
    below.path = levels_[at].path;
    if (!below.path.empty()) below.path += '.';
    below.path += ascii_lower(db_.name(e.name));
    levels_.push_back(std::move(below));
    made = static_cast<std::uint32_t>(levels_.size() - 1);
    return true;
}

} // namespace spice::query
