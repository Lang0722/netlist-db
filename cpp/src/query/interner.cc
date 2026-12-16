#include "query/interner.h"

#include <algorithm>
#include <cassert>
#include <cstring>

#include "text/chars.h"

namespace spice::query {

namespace {

constexpr std::size_t kMaxBuiltins = 64;
constexpr std::size_t kFirstSlots = 16;
// A slot keeps the low half of a hash, which must give the place of its
// name in the table.
constexpr std::size_t kMaxSlots = std::size_t{1} << 32;

// Whether a table of `slots` slots has room for `names` names: at most 7/8
// of the slots are used.
bool has_room(std::size_t slots, std::size_t names) { return 8 * names <= 7 * slots; }

// The half of `hash` that a slot keeps
std::uint32_t kept_half(std::uint64_t hash) { return static_cast<std::uint32_t>(hash); }

// The value of the slot of `sym`, a name of hash `hash`, and its two parts
std::uint64_t slot_value(Sym sym, std::uint64_t hash) {
    return (std::uint64_t{kept_half(hash)} << 32) | (std::uint64_t{sym.index} + 1);
}
Sym sym_in(std::uint64_t slot) { return Sym{static_cast<std::uint32_t>(slot) - 1}; }
std::uint32_t hash_in(std::uint64_t slot) { return static_cast<std::uint32_t>(slot >> 32); }

__extension__ typedef unsigned __int128 Wide;

// One step of the hash: 8 more bytes, then a multiply whose high half is
// folded into its low half. A plain multiply carries a byte only to the
// bits above it: names that differ only in the top byte of their 8-byte
// words would then differ only in the top bits of the hash. The fold
// carries each bit to all the bits.
std::uint64_t mix(std::uint64_t hash, std::uint64_t word) {
    constexpr std::uint64_t kMultiplier = 0xf1357aea2e62a9c5;
    Wide product = static_cast<Wide>(hash + ascii_lower_8(word)) * kMultiplier;
    return static_cast<std::uint64_t>(product) ^ static_cast<std::uint64_t>(product >> 64);
}

} // namespace

std::uint64_t ascii_lower_8(std::uint64_t word) {
    constexpr std::uint64_t kLow7 = 0x7f7f7f7f7f7f7f7f;
    constexpr std::uint64_t kHigh = 0x8080808080808080;
    std::uint64_t low7 = word & kLow7;
    // For each byte, with no carry between bytes: bit 7 is set when the
    // low 7 bits are at least `A` (0x41), and when they are above `Z`
    // (0x5a).
    std::uint64_t from_a = low7 + 0x3f3f3f3f3f3f3f3f;
    std::uint64_t after_z = low7 + 0x2525252525252525;
    // (`~word`: a byte with bit 7 set is not ASCII)
    std::uint64_t upper = from_a & ~after_z & ~word & kHigh;
    // Bit 7 moves to bit 5 (0x20): `A` + 0x20 is `a`.
    return word | (upper >> 2);
}

std::uint64_t hash_ignore_case(std::string_view name) {
    std::uint64_t hash = name.size();
    std::size_t at = 0;
    for (; at + 8 <= name.size(); at += 8) {
        std::uint64_t word;
        std::memcpy(&word, name.data() + at, 8);
        hash = mix(hash, word);
    }
    if (at < name.size()) {
        std::uint64_t word = 0;
        std::memcpy(&word, name.data() + at, name.size() - at);
        hash = mix(hash, word);
    }
    return hash;
}

Interner::Interner(std::initializer_list<std::string_view> names) {
    for (std::string_view name : names) {
        Sym sym = add(name);
        assert(sym.index < kMaxBuiltins);
        unspelled_ |= std::uint64_t{1} << sym.index;
    }
}

void Interner::reserve(std::size_t names) {
    ends_.reserve(names);
    while (!has_room(slots_.size(), names)) grow();
}

void Interner::clear() {
    // a small table is emptied faster than it is made again
    constexpr std::size_t kKeptSlots = 64;
    text_.clear();
    ends_.clear();
    unspelled_ = 0;
    if (slots_.size() > kKeptSlots) {
        slots_ = {};
    } else {
        std::fill(slots_.begin(), slots_.end(), 0);
    }
}

Sym Interner::intern(std::string_view name) {
    Sym sym = add(name);
    if (unspelled_ != 0 && sym.index < kMaxBuiltins &&
        (unspelled_ & (std::uint64_t{1} << sym.index)) != 0) {
        unspelled_ &= ~(std::uint64_t{1} << sym.index);
        // (the two spellings have the same length)
        std::size_t start = sym.index == 0 ? 0 : ends_[sym.index - 1];
        text_.replace(start, name.size(), name);
    }
    return sym;
}

Sym Interner::builtin(std::string_view name) {
    Sym sym = add(name);
    assert(sym.index < kMaxBuiltins);
    return sym;
}

bool Interner::find(std::string_view name, Sym& sym) const {
    if (slots_.empty()) return false;
    std::uint64_t slot = slots_[slot_of(name, hash_ignore_case(name))];
    if (slot == 0) return false;
    sym = sym_in(slot);
    return true;
}

std::string_view Interner::name(Sym sym) const {
    std::size_t start = sym.index == 0 ? 0 : ends_[sym.index - 1];
    return std::string_view(text_).substr(start, ends_[sym.index] - start);
}

Sym Interner::add(std::string_view name) {
    if (!has_room(slots_.size(), ends_.size() + 1)) grow();
    std::uint64_t hash = hash_ignore_case(name);
    std::size_t slot = slot_of(name, hash);
    if (slots_[slot] != 0) return sym_in(slots_[slot]);
    Sym sym{static_cast<std::uint32_t>(ends_.size())};
    text_.append(name);
    ends_.push_back(static_cast<std::uint32_t>(text_.size()));
    slots_[slot] = slot_value(sym, hash);
    return sym;
}

void Interner::grow() {
    std::vector<std::uint64_t> old = std::move(slots_);
    slots_.assign(old.empty() ? kFirstSlots : 2 * old.size(), 0);
    assert(slots_.size() <= kMaxSlots);
    for (std::uint64_t slot : old) {
        if (slot != 0) slots_[empty_slot(hash_in(slot))] = slot;
    }
}

std::size_t Interner::slot_of(std::string_view name, std::uint64_t hash) const {
    std::size_t mask = slots_.size() - 1;
    std::size_t slot = hash & mask;
    for (; slots_[slot] != 0; slot = (slot + 1) & mask) {
        if (hash_in(slots_[slot]) != kept_half(hash)) continue;
        if (equals_ignore_case(this->name(sym_in(slots_[slot])), name)) break;
    }
    return slot;
}

std::size_t Interner::empty_slot(std::uint64_t hash) const {
    std::size_t mask = slots_.size() - 1;
    std::size_t slot = hash & mask;
    while (slots_[slot] != 0) slot = (slot + 1) & mask;
    return slot;
}

} // namespace spice::query
