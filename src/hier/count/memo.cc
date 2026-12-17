// The memo of the counting walk: the numbers of lists and contexts, the keys,
// and which counts are kept.
#include "hier/count/memo.h"

#include <algorithm>
#include <cstring>
#include <utility>

#include "text/chars.h"

namespace spice {

namespace {

// After kTrial misses, a definition found less than once per kFoundOneIn
// misses is no longer kept.
constexpr std::uint64_t kTrial = 4096;
constexpr std::uint64_t kFoundOneIn = 16;

// Past this the memo is emptied: it misses more and counts the same.
constexpr std::size_t kMaxEntries = std::size_t{1} << 22;

} // namespace

namespace {

void add_called(const Level& level, std::unordered_set<std::string>& out) {
    for (const ElementLine& line : level.elements) {
        if (line.kind() == RecordKind::SubcktCall) {
            out.insert(ascii_lower(line.text(line.subckt_call().subckt)));
        }
    }
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) add_called(branch.level, out);
    }
    for (const SubcktDef& def : level.subckts) add_called(def.body, out);
}

} // namespace

std::unordered_set<std::string> called_names(const Netlist& netlist) {
    std::unordered_set<std::string> out;
    add_called(netlist.top, out);
    for (const Level& run : netlist.alters) add_called(run, out);
    return out;
}

Lists::Lists(std::unordered_set<std::string> called)
    : only_called_(true), called_(std::move(called)) {}

ListNumber Lists::below(ListNumber above, const Level& level) {
    // A subckt that no line calls changes no lookup (it can only shadow a
    // name that nothing looks up)
    auto is_called = [&](const SubcktDef& def) {
        return !only_called_ || called_.count(ascii_lower(def.name())) != 0;
    };
    if (level.models.empty() &&
        std::none_of(level.subckts.begin(), level.subckts.end(), is_called)) {
        return above;
    }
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
