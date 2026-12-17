// The caveats of a walked path: the lines and definitions on it that make
// HSPICE reject the deck.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "query/old/paths/walk.h"

namespace spice::query::old {

// The first caveat of a kind, with the number of the others
class Capped {
  public:
    // `what`: one thing that has the problem (`line`, `subckt`)
    explicit Capped(const char* what) : what_(what) {}

    // `text` is kept only for the first
    void add(std::string text);
    void add_to(std::vector<std::string>& caveats) const;

  private:
    const char* what_;
    std::string first_;
    std::size_t more_ = 0;
};

// Beyond `walked.caveats`: an X line or the end element with a port count
// mismatch, `m` <= 0 or a repeated name, a call cycle, or a definition
// defined twice. One caveat per kind.
std::vector<std::string> path_caveats(const Database& db, const Walk& walked);

} // namespace spice::query::old
