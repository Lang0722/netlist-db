// A value of the deck, or of each of its definitions, that a query makes
// when it first asks for it, and that is kept for the later queries.
//
// A loaded deck is read by many queries, and from several threads at
// once. The first thread that asks for a value makes it; a thread that
// asks meanwhile waits for it. The definitions that no query asks about
// cost one empty slot each.
#pragma once

#include <cstddef>
#include <memory>
#include <mutex>

#include "query/ids.h"

namespace spice::query {

// A value of the whole deck
template <class T>
class Lazy {
  public:
    // Makes room for the value, which is not made yet
    void reset() { slot_ = std::make_unique<Slot>(); }

    // The value: `make()` gives it when this is the first call.
    template <class Make>
    const T& get(Make make) const {
        std::call_once(slot_->once, [&] { slot_->value = make(); });
        return slot_->value;
    }

  private:
    struct Slot {
        std::once_flag once;
        T value;
    };
    std::unique_ptr<Slot> slot_;
};

// A value of each definition
template <class T>
class LazyByDef {
  public:
    // Makes room for the values of `defs` definitions, with none made yet
    void reset(std::size_t defs) { slots_ = std::make_unique<Slot[]>(defs); }

    // The value of `def`: `make()` gives it when this is the first call
    // for `def`.
    template <class Make>
    const T& get(DefId def, Make make) const {
        Slot& slot = slots_[def.index];
        std::call_once(slot.once, [&] { slot.value = make(); });
        return slot.value;
    }

  private:
    struct Slot {
        std::once_flag once;
        T value;
    };
    std::unique_ptr<Slot[]> slots_;
};

} // namespace spice::query
