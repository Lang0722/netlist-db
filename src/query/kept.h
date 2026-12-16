// Elements that a query reads again from a file after the load: the
// parasitic R and C of an included DSPF, which the load counts but does
// not hold (dspf/files.h). Each line that a query names is lowered then
// (dspf/element.h), and kept here for the life of the deck
// (`KeptElements`, which a query adds to through a `const Database`): its
// element, pins, parameters and text.
//
// An element kept here is an `ElemAt` whose `elem` has `kKeptTag` set;
// its texts and lines are those of a file index of its own (the same
// number). The accessors of `Database` (`element`, `pins_of`,
// `params_of`, `rcl_end`, `file_text`, `file_loc`, `name`) take both
// kinds, so the readings of an element (`element_info`,
// `resolve_element`, rcl.h) work on both.
//
// The invariants:
// - An element, once kept, is never moved or dropped while the deck
//   lives, so a reference to it lives as long as the deck.
// - What a query adds changes no answer of another query: an element is
//   found only by its line or its name, and a name that a line adds to
//   the names gets a Sym with `kKeptTag` set, which `Database::name`
//   spells and `Interner::find` never gives.
//
// The locks: one line is lowered at a time (`keep` holds a lock of its
// own while it makes an element; the read of the file that found the line
// runs before, with no lock), and every other access takes a second lock
// for the time of a lookup. `keep` takes them in that order, so they
// cannot deadlock.
//
// Bounds: at most `kMaxKept` elements are kept (a query past it gets an
// error that says so), and at most `kMaxMisses` names that named no
// parasitic line are remembered (then they are forgotten all at once):
// memory follows the lines that queries named, with a bound.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "query/ids.h"
#include "query/interner.h"

namespace spice::query {

struct Element;
struct ParamDef;

// The most elements kept
constexpr std::size_t kMaxKept = std::size_t{1} << 20;
// The most names remembered as naming no parasitic line
constexpr std::size_t kMaxMisses = std::size_t{1} << 12;
// Set in the index of a kept element (`ElemAt::elem`), in the file index
// of its text, and in the Sym of a name that only kept elements have
constexpr std::uint32_t kKeptTag = std::uint32_t{1} << 31;

inline bool is_kept(ElemAt at) { return (at.elem & kKeptTag) != 0; }

// One kept element
struct KeptElement;

class KeptElements {
  public:
    KeptElements();
    ~KeptElements();
    KeptElements(KeptElements&&) noexcept;
    KeptElements& operator=(KeptElements&&) noexcept;

    // Why an element was not kept
    enum class Keep : std::uint8_t {
        Kept,
        Full,         // `kMaxKept` are kept already
        NotAnElement, // the line does not lower to an element
    };
    // Makes the element of a statement, whose texts and lines are those
    // of the file index `file`. False when the statement is no element.
    using Make = std::function<bool(std::uint32_t file, KeptElement& made)>;

    // Sets `elem` to the kept element of the statement at `at` in
    // `holder`, made by `make` when it is not kept yet.
    Keep keep(DefId holder, LocIdx at, const Make& make, std::uint32_t& elem) const;

    // Sets `elem` to the kept element named `name` (any letter case) in
    // `holder`, when a query found it already.
    bool named(DefId holder, std::string_view name, std::uint32_t& elem) const;
    // Notes that the kept element `elem` of `holder` is named `name`.
    void set_named(DefId holder, std::string_view name, std::uint32_t elem) const;
    // Sets `close` to the close names of `name` in `holder`, when a query
    // found that it names no parasitic line.
    bool missed(DefId holder, std::string_view name, std::vector<std::string>& close) const;
    // Notes that `name` names no parasitic line of `holder`, and its
    // close names.
    void set_missed(DefId holder, std::string_view name, std::vector<std::string> close) const;

    // The kept element `elem`, or of the file index `file`
    const KeptElement& get(std::uint32_t elem) const;

    // The Sym of the name `name` of a kept line that the deck does not
    // have, in this spelling when it is new
    Sym add_name(std::string_view name) const;
    // The name of such a Sym
    std::string_view name(Sym sym) const;

  private:
    struct Store;
    std::unique_ptr<Store> store_;
};

} // namespace spice::query
