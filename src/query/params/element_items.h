// The parameters that an element line gives, before they have values:
// what `resolve_element` resolves, one answer for each.
//
// - R, C, L: the words after the nodes as HSPICE reads them (rcl.h).
// - V, I: `dc` first, then the others in the order of the line. A line
//   with no DC value takes it from its function at t=0, or 0 with no
//   function; an AC magnitude with no phase has the phase 0 (golden
//   `src_ac_default_phase`). The waveform itself has no single value.
// - X: an override is evaluated in the scope of the instance that the
//   line makes, when the line binds to a definition on the path; `m` and
//   a number in the scope of the line (golden `ovr_scope_more_local`).
// - M, Q, D: the parameters of the line.
// - a type with no reader: its parameters, with no value.
#pragma once

#include <string>
#include <vector>

#include "query/model.h"
#include "query/params/scope.h"

namespace spice::query {

// One parameter of an element, as it is read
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
    Sym sym = kNoSym; // of `name`, when the deck has the name
    Source source = Source::Param;
    const ParamDef* param = nullptr;
    const ParamDef* td = nullptr;
    std::string text;
    LocIdx loc;
    double number = 0;
    std::vector<std::string> caveats;
    // An override of an X line that binds to a definition: its text is
    // evaluated in the scope of the new instance (see `Text::Kind`), not
    // in the scope of the definition that holds the line.
    bool in_new_instance = false;
};

// The items of an element, its model and the caveats on the element
struct ElementItems {
    std::vector<Item> items;
    Sym model = kNoSym;
    std::vector<std::string> caveats;
};

// The items of the element `at`. `last`: whether the scopes of the call
// go on into the instance that an X line makes.
ElementItems element_items(const Database& db, ElemAt at, LastLine last);

} // namespace spice::query
