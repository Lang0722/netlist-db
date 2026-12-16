// A set of names, in any letter case.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "query/interner.h"

namespace spice::query {

class NameSet {
  public:
    void add(std::string_view name) { names_.intern(name); }
    bool has(std::string_view name) const {
        Sym found;
        return names_.find(name, found);
    }
    std::size_t size() const { return names_.size(); }
    // In order of addition, in its first spelling
    std::string_view name(std::size_t index) const {
        return names_.name(Sym{static_cast<std::uint32_t>(index)});
    }

  private:
    Interner names_;
};

} // namespace spice::query
