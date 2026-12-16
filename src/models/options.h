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
    bool wnflag = true; // bins compare the width per finger, when the line does not say
    bool wl = false;    // the first value after the model name is W, the second L
};

// The options of `top` and its active branches. Only a plain number sets
// `scale`, `scalm`, `defl` and `defw`: the last one wins, and 0 or below
// gives the default back; HSPICE ignores `'7u'`, a name, an expression.
// `wnflag` counts alone, with a number, or with a number in quotes. `wl`
// counts anywhere in the deck, also in an unused subckt.
ModelOptions model_options(const Level& top, const std::vector<const Level*>& active);

// `text`: the text of an expression value. False when the item sets
// nothing: an expression that is not a plain number.
bool wnflag_item(const Value& value, std::string_view text, bool& flag);

// Only `wl` and `wl=1` set the option.
bool wl_item(const Value& value);

} // namespace spice
