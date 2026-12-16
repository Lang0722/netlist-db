#include "query/paths/elem_names.h"

#include <algorithm>

#include "query/model.h"

namespace spice::query {

namespace {

// The slot where the search of `name` starts in a table of `size` slots
// (a power of 2)
std::size_t first_slot(Sym name, std::size_t size) {
    const std::uint64_t mixed = name.index * 0x9e3779b97f4a7c15ULL;
    return static_cast<std::size_t>(mixed >> 32) & (size - 1);
}

} // namespace

ElemNames::ElemNames(const Database& db, const Def& def) {
    std::size_t count = 0;
    for (const Element& e : def.elements) count += e.alter == 0;
    std::size_t size = 4;
    while (size < 2 * count) size *= 2;
    slots_.assign(size, 0);

    for (std::size_t i = 0; i < def.elements.size(); ++i) {
        const Element& e = def.elements[i];
        if (e.alter != 0) continue;
        std::size_t slot = first_slot(e.name, size);
        while (slots_[slot] != 0 && def.elements[slots_[slot] - 1].name != e.name) {
            slot = (slot + 1) & (size - 1);
        }
        // the first line of a name keeps it
        if (slots_[slot] != 0) continue;
        slots_[slot] = static_cast<std::uint32_t>(i + 1);
        longest_ = std::max(longest_, db.name(e.name).size());
    }
}

std::uint32_t ElemNames::find(const Def& def, Sym name) const {
    if (slots_.empty()) return kNoElem;
    const std::size_t size = slots_.size();
    for (std::size_t slot = first_slot(name, size);; slot = (slot + 1) & (size - 1)) {
        if (slots_[slot] == 0) return kNoElem;
        if (def.elements[slots_[slot] - 1].name == name) return slots_[slot] - 1;
    }
}

std::uint32_t element_named(const Database& db, DefId def, std::string_view name) {
    Sym sym;
    if (!db.names.find(name, sym)) return kNoElem;
    const Def& d = db.def(def);
    return db.elem_names.get(def, [&] { return ElemNames(db, d); }).find(d, sym);
}

std::vector<PathCandidate> path_candidates(const Database& db, DefId def, std::string_view rest) {
    const Def& d = db.def(def);
    const ElemNames& names = db.elem_names.get(def, [&] { return ElemNames(db, d); });

    std::vector<PathCandidate> found;
    auto look_up = [&](std::size_t end) {
        Sym name;
        if (!db.names.find(rest.substr(0, end), name)) return;
        const std::uint32_t elem = names.find(d, name);
        if (elem != kNoElem) found.push_back({end, elem});
    };
    const std::size_t scan = std::min(names.longest() + 1, rest.size());
    for (std::size_t end = 1; end < scan; ++end) {
        if (rest[end] == '.') look_up(end);
    }
    if (rest.size() <= names.longest()) look_up(rest.size());
    std::sort(found.begin(), found.end(),
              [](const PathCandidate& a, const PathCandidate& b) { return a.elem < b.elem; });
    return found;
}

} // namespace spice::query
