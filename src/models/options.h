// The `.option` values that choose models: `scale`, `scalm`, `defl`,
// `defw`, `wnflag` and `wl`.
#pragma once

#include <string_view>
#include <vector>

#include "spice/netlist.h"

namespace spice {

struct ModelOptions {
    double scale = 1.0;
    double scalm = 1.0;
    double defl = 1e-4;
    double defw = 1e-4;
    // Whether bins compare the width per finger when the line does not say
    bool wnflag = true;
    // The first value after the model name is W, and the second one L
    bool wl = false;
};

// The options of the top level `top` and of its active branches `active`.
//
// Only a plain number sets `scale`, `scalm`, `defl` and `defw`: the last
// one wins, and one of 0 or below gives the default back. HSPICE ignores
// the other values (`'7u'`, a name, an expression). `wnflag` alone, with a
// number, or with a number in quotes counts. `wl` counts anywhere in the
// deck, also in a subckt that is not used: only `wl` and `wl=1` set it.
ModelOptions model_options(const Level& top, const std::vector<const Level*>& active);

// What an `.option wnflag` item with the value `value` sets (`text`: the
// text of the value, when it is an expression). False when it sets
// nothing: an expression that is not a plain number.
bool wnflag_item(const Value& value, std::string_view text, bool& flag);

// Whether an `.option wl` item with the value `value` sets the option:
// only `wl` and `wl=1` do.
bool wl_item(const Value& value);

} // namespace spice
