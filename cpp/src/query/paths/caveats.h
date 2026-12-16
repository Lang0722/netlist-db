// The caveats of a walked path: the lines and the definitions on it that
// make HSPICE reject the deck.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "query/paths/walk.h"

namespace spice::query {

// A caveat of one kind that counts the others of its kind: the first one
// is given, with the number of the others.
class Capped {
  public:
    // `what` names one thing that has the problem (`line`, `subckt`)
    explicit Capped(const char* what) : what_(what) {}

    // Adds one more caveat; `text` is used when it is the first
    void add(std::string text);
    // Adds the caveat, with the number of the others, to `caveats`, when
    // there is one
    void add_to(std::vector<std::string>& caveats) const;

  private:
    const char* what_;
    std::string first_;
    std::size_t more_ = 0;
};

// The caveats of an answer about the walked path `walked` (beyond its own
// `caveats`): HSPICE rejects the deck because of an X line on the path or
// the element at its end (a node count that is not the port count, `m` <=
// 0 as written, a name of more than one line), a call cycle, or a
// definition on the path that is defined more than once. One caveat for
// each kind, with the number of the other lines or definitions of that
// kind.
std::vector<std::string> path_caveats(const Database& db, const Walk& walked);

} // namespace spice::query
