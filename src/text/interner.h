// Interned names, compared in any ASCII letter case (as HSPICE does): two
// spellings of one name get one Sym. Each name is kept in its first spelling.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace spice {

struct Sym {
    std::uint32_t index = 0;

    friend bool operator==(Sym a, Sym b) { return a.index == b.index; }
    friend bool operator!=(Sym a, Sym b) { return a.index != b.index; }
    friend bool operator<(Sym a, Sym b) { return a.index < b.index; }
};

class Interner {
  public:
    void reserve(std::size_t names);
    // Keeps the memory of the names; a table that grew large is given back.
    void clear();

    Sym intern(std::string_view name);
    bool find(std::string_view name, Sym& sym) const;

    // For answers only: compare Syms, not these texts.
    std::string_view name(Sym sym) const;
    std::size_t size() const { return ends_.size(); }
    std::size_t text_bytes() const { return text_.size(); }

  private:
    void grow();
    // The slot that holds `name`, else the empty one where it goes
    std::size_t slot_of(std::string_view name, std::uint64_t hash) const;
    std::size_t empty_slot(std::uint64_t hash) const;

    std::string text_; // the names, one after another
    // The end of each name in `text_`, by Sym
    std::vector<std::uint32_t> ends_;
    // Open addressing, linear probe: a slot is 0, or (low hash half << 32) |
    // (Sym index + 1). Names are compared only when the hashes agree, and the
    // table grows without reading names. Power-of-2 size, at most 7/8 used: a
    // small table matters more than short probes.
    std::vector<std::uint64_t> slots_;
};

// A hash of `name` in ASCII lower case. Every byte reaches every bit, so long
// names that differ in one byte spread over the whole table.
std::uint64_t hash_ignore_case(std::string_view name);

// The 8 bytes of `word` with ASCII upper case letters in lower case
std::uint64_t ascii_lower_8(std::uint64_t word);

} // namespace spice
