#include "query/kept.h"

#include <deque>
#include <map>
#include <mutex>
#include <tuple>
#include <unordered_map>
#include <utility>

#include "query/model.h"
#include "text/chars.h"

namespace spice::query {

namespace {

// A name in a definition: the index of the definition, and the name in
// lower case
using NameKey = std::pair<std::uint32_t, std::string>;

NameKey name_key(DefId holder, std::string_view name) {
    return {holder.index, ascii_lower(name)};
}

} // namespace

struct KeptElements::Store {
    // Held while an element is made: one line is lowered at a time
    std::mutex making;
    // By (definition, file and line of the statement): the element
    std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>, std::uint32_t> by_line;

    // Guards what follows
    std::mutex mutex;
    // A deque: an element is never moved
    std::deque<KeptElement> elements;
    // By name: the element, so that a name asked again is not looked for
    // again
    std::map<NameKey, std::uint32_t> by_name;
    // By name: a name that named no parasitic line, with the close names
    // found then
    std::map<NameKey, std::vector<std::string>> misses;
    // The names that only kept elements have: the Sym of index
    // `kKeptTag + k` is `names[k]`
    std::deque<std::string> names;
    std::unordered_map<std::string, std::uint32_t> name_index; // by the name in lower case
};

KeptElements::KeptElements() : store_(std::make_unique<Store>()) {}
KeptElements::~KeptElements() = default;
KeptElements::KeptElements(KeptElements&&) noexcept = default;
KeptElements& KeptElements::operator=(KeptElements&&) noexcept = default;

KeptElements::Keep KeptElements::keep(DefId holder, LocIdx at, const Make& make,
                                      std::uint32_t& elem) const {
    Store& store = *store_;
    const std::lock_guard<std::mutex> making(store.making);
    const auto key = std::make_tuple(holder.index, at.file, at.line);
    const auto kept = store.by_line.find(key);
    if (kept != store.by_line.end()) {
        elem = kept->second;
        return Keep::Kept;
    }
    // (only this function adds elements, under `making`)
    const std::size_t next = store.by_line.size();
    if (next >= kMaxKept) return Keep::Full;
    elem = kKeptTag | static_cast<std::uint32_t>(next);
    KeptElement made;
    if (!make(elem, made)) return Keep::NotAnElement;
    {
        const std::lock_guard<std::mutex> lock(store.mutex);
        store.elements.push_back(std::move(made));
    }
    store.by_line.emplace(key, elem);
    return Keep::Kept;
}

bool KeptElements::named(DefId holder, std::string_view name, std::uint32_t& elem) const {
    const std::lock_guard<std::mutex> lock(store_->mutex);
    const auto found = store_->by_name.find(name_key(holder, name));
    if (found == store_->by_name.end()) return false;
    elem = found->second;
    return true;
}

void KeptElements::set_named(DefId holder, std::string_view name, std::uint32_t elem) const {
    const std::lock_guard<std::mutex> lock(store_->mutex);
    store_->by_name[name_key(holder, name)] = elem;
}

bool KeptElements::missed(DefId holder, std::string_view name,
                          std::vector<std::string>& close) const {
    const std::lock_guard<std::mutex> lock(store_->mutex);
    const auto found = store_->misses.find(name_key(holder, name));
    if (found == store_->misses.end()) return false;
    close = found->second;
    return true;
}

void KeptElements::set_missed(DefId holder, std::string_view name,
                              std::vector<std::string> close) const {
    const std::lock_guard<std::mutex> lock(store_->mutex);
    if (store_->misses.size() >= kMaxMisses) store_->misses.clear();
    store_->misses[name_key(holder, name)] = std::move(close);
}

const KeptElement& KeptElements::get(std::uint32_t elem) const {
    const std::lock_guard<std::mutex> lock(store_->mutex);
    return store_->elements[elem & ~kKeptTag];
}

Sym KeptElements::add_name(std::string_view name) const {
    Store& store = *store_;
    const std::lock_guard<std::mutex> lock(store.mutex);
    const auto next = static_cast<std::uint32_t>(store.names.size());
    const auto [at, is_new] = store.name_index.emplace(ascii_lower(name), next);
    if (is_new) store.names.emplace_back(name);
    return Sym{kKeptTag | at->second};
}

std::string_view KeptElements::name(Sym sym) const {
    const std::lock_guard<std::mutex> lock(store_->mutex);
    return store_->names[sym.index & ~kKeptTag];
}

} // namespace spice::query
