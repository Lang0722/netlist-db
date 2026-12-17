// How HSPICE reads the words after the nodes of an R, C or L line: the value,
// the model, TC1 and TC2, and whether it rejects the line. Independent of the
// instance path; every reader of such a line asks here.
// Rules measured on HSPICE: golden/NOTES.md, "Elements: R, C and L". In short,
// a word is a model only when a card of that name is visible from the line.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "query/answers.h"
#include "query/old/model.h"

namespace spice::query::old {

bool is_rcl(ElemKind kind);

struct RclItem {
    enum class Source : std::uint8_t {
        Param, // the parameter `param` of the line
        Word,  // the word `text` at `loc`: a word that names no visible card
        Fail,  // no value, for the reason `text` (`param`: the line's parameter, if any)
    };
    std::string name;
    Sym sym = kNoSym; // of `name`, when the deck has the name
    Source source = Source::Param;
    const ParamDef* param = nullptr;
    std::string text;
    LocIdx loc;
    std::vector<std::string> caveats;
};

struct RclReading {
    std::vector<RclItem> items; // the parameters; the value is named `r`, `c` or `l`
    Sym model = kNoSym;
    std::vector<std::string> caveats; // on the element
    // Why HSPICE rejects the line (`R1 1 0 rval rmod`); empty when it does not
    std::string rejected;
};

RclReading read_rcl(const Database& db, ElemAt at);

// The parameters as answers show them; `why` gets the reasons that the line
// has no value or is rejected.
std::vector<NameText> shown_params(const Database& db, const RclReading& reading,
                                   std::vector<std::string>& why);

// The model as HSPICE reads the line (`R1 1 0 rval 0.004` has none when no
// `.model rval` is visible); kNoSym when none.
Sym elem_model(const Database& db, DefId holder, std::size_t index);

// The nearest first-run card `name` in `def`, the definitions it is written
// inside, or the top level; null when none
const ModelDef* visible_model(const Database& db, DefId def, Sym name);

bool written_with_key(const Database& db, const ParamDef& p);

} // namespace spice::query::old
