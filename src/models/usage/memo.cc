#include "models/usage/memo.h"

#include <cstring>

namespace spice {

namespace {

// How many instances of a definition are read before judging how often
// they repeat
constexpr std::uint64_t kTrial = 4096;

// A definition whose instances are found in the memo less than once for
// this many missing ones, after kTrial missing, is not kept any more
constexpr std::uint64_t kFoundOneIn = 16;

// How many entries the memo holds at most: it is emptied then, misses
// more, and counts the same
constexpr std::size_t kMaxEntries = std::size_t{1} << 22;

} // namespace

ListNumber Lists::below(ListNumber above, const Level& level) {
    if (level.models.empty() && level.subckts.empty()) return above;
    ListNumber next = numbers_.size() + 1;
    return numbers_.emplace(std::make_pair(above, &level), next).first->second;
}

ListNumber Lists::with_branches(ListNumber above, const Level& level,
                                const std::vector<const Level*>& branches) {
    ListNumber list = below(above, level);
    for (const Level* branch : branches) list = below(list, *branch);
    return list;
}

bool has_own_context(const SubcktCall& x, const SubcktDef& def) {
    const Level& body = def.body;
    return !x.params.empty() || !def.def->params.empty() || !body.params.empty() ||
           !body.functions.empty() || !body.models.empty() || !body.subckts.empty() ||
           !body.blocks.empty();
}

void MemoKey::add(std::uint64_t number) {
    char raw[sizeof number];
    std::memcpy(raw, &number, sizeof number);
    bytes.append(raw, sizeof number);
}

void MemoKey::add(std::string_view text) {
    add(std::uint64_t{text.size()});
    bytes.append(text);
}

void MemoKey::add(const EvalResult& value) {
    if (value.ok) {
        std::uint64_t bits = 0;
        std::memcpy(&bits, &value.value, sizeof bits);
        bytes.push_back('v');
        add(bits);
    } else {
        bytes.push_back('e');
        add(value.error.message());
    }
}

void MemoKey::add_unbound() { bytes.push_back('n'); }

Memo::Memo(std::unordered_set<const SubcktDef*> reentrant) : unkept_(std::move(reentrant)) {}

Kept Memo::find(const SubcktDef* def, const std::string& key) {
    auto found = entries_.find(key);
    if (found == entries_.end()) return nullptr;
    uses_[def].found += 1;
    return found->second;
}

void Memo::keep(const SubcktDef* def, std::string key, Kept counts) {
    Uses& uses = uses_[def];
    uses.missing += 1;
    if (uses.missing >= kTrial && uses.found * kFoundOneIn < uses.missing) {
        unkept_.insert(def);
        return;
    }
    if (entries_.size() >= kMaxEntries) entries_.clear();
    entries_[std::move(key)] = std::move(counts);
}

} // namespace spice
