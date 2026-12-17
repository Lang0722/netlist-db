// Elements that a query reads again from a file after the load: the parasitic
// R and C of an included DSPF, which the load counts but does not hold. Each
// line that a query names is lowered then and kept for the life of the deck.
//
// A kept element is an `ElemAt` whose `elem` has `kKeptTag` set; its texts and
// lines are those of a file index of its own (the same number). The accessors
// of `Database` take both kinds.
//
// Invariants:
// - A kept element is never moved or dropped, so references to it live as
//   long as the deck.
// - What a query adds changes no other answer: a kept element is found only by
//   its line or its name, and a name it adds gets a Sym with `kKeptTag` set,
//   which `Interner::find` never gives.
// - Locks: `making` (one line lowered at a time), then `mutex` for each
//   lookup; `keep` takes them in that order, so they cannot deadlock.
// - Memory is bounded: `kMaxKept` elements, `kMaxMisses` remembered misses
//   (then forgotten all at once).
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "query/old/ids.h"
#include "text/interner.h"

namespace spice::query::old {

struct Element;
struct ParamDef;

constexpr std::size_t kMaxKept = std::size_t{1} << 20;
// Names remembered as naming no parasitic line
constexpr std::size_t kMaxMisses = std::size_t{1} << 12;
// Set in the index of a kept element (`ElemAt::elem`), in the file index
// of its text, and in the Sym of a name that only kept elements have
constexpr std::uint32_t kKeptTag = std::uint32_t{1} << 31;

inline bool is_kept(ElemAt at) { return (at.elem & kKeptTag) != 0; }

struct KeptElement;

class KeptElements {
  public:
    KeptElements();
    ~KeptElements();
    KeptElements(KeptElements&&) noexcept;
    KeptElements& operator=(KeptElements&&) noexcept;

    enum class Keep : std::uint8_t {
        Kept,
        Full,         // `kMaxKept` are kept already
        NotAnElement, // the line does not lower to an element
    };
    // Makes the element of a statement, with texts and lines under the file
    // index `file`. False when the statement is no element.
    using Make = std::function<bool(std::uint32_t file, KeptElement& made)>;

    // Sets `elem` to the kept element of the statement at `at` in
    // `holder`, made by `make` when it is not kept yet.
    Keep keep(DefId holder, LocIdx at, const Make& make, std::uint32_t& elem) const;

    // Sets `elem` to the element named `name` (any case) in `holder`, when a
    // query found it already.
    bool named(DefId holder, std::string_view name, std::uint32_t& elem) const;
    void set_named(DefId holder, std::string_view name, std::uint32_t elem) const;
    // Sets `close` to the close names of `name`, when a query found that it
    // names no parasitic line of `holder`.
    bool missed(DefId holder, std::string_view name, std::vector<std::string>& close) const;
    void set_missed(DefId holder, std::string_view name, std::vector<std::string> close) const;

    // By `elem` or by its file index (the same number)
    const KeptElement& get(std::uint32_t elem) const;

    // The Sym of a name of a kept line that the deck does not have; the
    // first spelling is kept.
    Sym add_name(std::string_view name) const;
    std::string_view name(Sym sym) const;

  private:
    struct Store;
    std::unique_ptr<Store> store_;
};

} // namespace spice::query::old
