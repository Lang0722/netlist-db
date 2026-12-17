// A value of the deck, or of each definition, made by the first query that
// asks and kept for later ones. Thread-safe: the first thread makes it, others
// wait. A definition no query asks about costs one empty slot.
#pragma once

#include <cstddef>
#include <memory>
#include <mutex>

#include "query/old/ids.h"

namespace spice::query::old {

template <class T>
class Lazy {
  public:
    void reset() { slot_ = std::make_unique<Slot>(); }

    // `make()` gives the value on the first call.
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

template <class T>
class LazyByDef {
  public:
    void reset(std::size_t defs) { slots_ = std::make_unique<Slot[]>(defs); }

    // `make()` gives the value on the first call for `def`.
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

} // namespace spice::query::old
