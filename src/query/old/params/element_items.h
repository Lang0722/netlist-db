// The parameters of an element line, before they have values: what
// `resolve_element` resolves.
//
// - R, C, L: the words after the nodes as HSPICE reads them (rcl.h).
// - V, I: `dc` first, then the line order. No DC value: the function at
//   t=0, else 0; an AC magnitude with no phase has phase 0 (golden
//   `src_ac_default_phase`).
// - X: overrides in the scope of the new instance; `m` and a number in the
//   scope of the line (golden `ovr_scope_more_local`).
// - M, Q, D: the parameters of the line; a type with no reader: the same,
//   with no value.
#pragma once

#include <string>
#include <vector>

#include "query/old/model.h"
#include "query/old/params/scope.h"

namespace spice::query::old {

struct Item {
    enum class Source : std::uint8_t {
        Param,   // the parameter `param` of the line
        Word,    // the word `text` of the line `loc`, read as the value (an R, C or L word
                 // that names no visible `.model`)
        Fail,    // no value, for the reason `text` (`param`: the parameter of the line, if any)
        Builtin, // the value `number`, which HSPICE gives with no text; `text` describes it
        // The DC value of a source with none: the function `param` at t=0, with the `TD=`
        // parameter `td` of the line (or null)
        SourceT0,
    };
    std::string name;
    Sym sym = kNoSym; // kNoSym when the deck has no such name
    Source source = Source::Param;
    const ParamDef* param = nullptr;
    const ParamDef* td = nullptr;
    std::string text;
    LocIdx loc;
    double number = 0;
    std::vector<std::string> caveats;
    // An override evaluated in the scope of the new instance, not the holder
    bool in_new_instance = false;
};

struct ElementItems {
    std::vector<Item> items;
    Sym model = kNoSym;
    std::vector<std::string> caveats;
};

ElementItems element_items(const Database& db, ElemAt at, LastLine last);

} // namespace spice::query::old
