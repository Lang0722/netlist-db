// Interned names, compared in any letter case.
//
// HSPICE names ignore the case of ASCII letters. A Sym stands for a name
// in any such case: two spellings of one name get one Sym, so comparing
// Syms is comparing names. The table keeps each name once, in the spelling
// it was first interned with; `name` gives that spelling, for answers
// only.
//
// The model of the queries adds some names itself (`r` for the value of a
// resistor, `w` for a width given by its place, the model types, ...).
// Such a built-in name is not a spelling of the deck: the interner is made
// with these names first, and the first spelling of the deck replaces
// theirs.
#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace spice::query {

// An interned name: its place in the Interner
struct Sym {
    std::uint32_t index = 0;

    friend bool operator==(Sym a, Sym b) { return a.index == b.index; }
    friend bool operator!=(Sym a, Sym b) { return a.index != b.index; }
    friend bool operator<(Sym a, Sym b) { return a.index < b.index; }
};

class Interner {
  public:
    Interner() = default;
    // An interner that holds the built-in names `names` (at most 64
    // different ones) as its first Syms.
    explicit Interner(std::initializer_list<std::string_view> names);

    // Makes room for `names` names
    void reserve(std::size_t names);
    // Forgets every name, to start again. The memory of the names stays
    // for the next ones; a table that grew large is given back.
    void clear();

    // The Sym of `name`, a spelling of the deck. A new name is added in
    // this spelling, and a built-in name that the deck did not spell yet
    // takes it.
    Sym intern(std::string_view name);
    // The Sym of the built-in name `name`. Unlike `intern`, it gives the
    // name no spelling.
    Sym builtin(std::string_view name);
    // Sets `sym` to the Sym of `name` when it was interned
    bool find(std::string_view name, Sym& sym) const;

    // The name of `sym` in its first spelling. For answers only: compare
    // Syms, not these texts.
    std::string_view name(Sym sym) const;
    // The number of different names
    std::size_t size() const { return ends_.size(); }
    // The bytes of the names, one after another
    std::size_t text_bytes() const { return text_.size(); }

  private:
    Sym add(std::string_view name);
    void grow();
    // The slot of `name`, whose hash is `hash`, in `slots_`: the one that
    // holds it, else the empty one where it goes.
    std::size_t slot_of(std::string_view name, std::uint64_t hash) const;
    // The first empty slot for a name of hash `hash`
    std::size_t empty_slot(std::uint64_t hash) const;

    // The names, one after another, each in its first spelling
    std::string text_;
    // The end of each name in `text_`, by Sym. A name starts where the one
    // before it ends.
    std::vector<std::uint32_t> ends_;
    // An open hash table: a slot is 0, or holds the index of a Sym plus 1
    // in its low half and the low half of the hash of the name in its
    // high half. A name is looked for from the slot of its hash on, slot
    // by slot; the text of a name is read only when the hashes agree. The
    // table grows without reading the names again. The size is a power of
    // 2 and at most 7/8 of the slots are used: a small table matters more
    // than short searches, which compare one number for each slot.
    std::vector<std::uint64_t> slots_;
    // The built-in names that the deck did not spell yet: bit `k` for the
    // Sym of index `k`.
    std::uint64_t unspelled_ = 0;
};

// A hash of `name` in ASCII lower case: two names that differ only in the
// case of ASCII letters have the same hash. It mixes every byte into every
// bit of the hash, so that long names that differ in one byte spread over
// the whole table.
std::uint64_t hash_ignore_case(std::string_view name);

// The 8 bytes of `word` with each ASCII upper case letter in lower case
std::uint64_t ascii_lower_8(std::uint64_t word);

} // namespace spice::query
