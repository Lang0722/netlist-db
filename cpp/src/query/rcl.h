// How HSPICE reads the words after the nodes of an R, C or L line: which
// word is the value, which the model, which TC1 and TC2, and whether
// HSPICE rejects the line. The reading does not depend on the instance
// path, so every reader of such a line asks here: the values of an
// element, its model, and the checks of the load.
//
// A word after the nodes is a model only when a `.model` card of that
// name is visible from the line. With no such card, `R1 a 0 rval 0.004`
// reads as the value `rval` and TC1 0.004, and `L1 a b lval lmod` as the
// value `lval` and the model `lmod`, each with a caveat; an `r=` after
// such a name is not used.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "query/answers.h"
#include "query/model.h"

namespace spice::query {

// Whether `kind` is an R, C or L line
bool is_rcl(ElemKind kind);

// One parameter of an R, C or L line, as HSPICE reads it
struct RclItem {
    enum class Source : std::uint8_t {
        Param, // the parameter `param` of the line
        Word,  // the word `text` of the line `loc`: a word that names no visible card
        Fail,  // no value, for the reason `text` (`param`: the parameter of the line, if any)
    };
    std::string name;
    Sym sym = kNoSym; // of `name`, when the deck has the name
    Source source = Source::Param;
    const ParamDef* param = nullptr;
    std::string text;
    LocIdx loc;
    std::vector<std::string> caveats;
};

// An R, C or L line as HSPICE reads it
struct RclReading {
    std::vector<RclItem> items; // the parameters; the value is named `r`, `c` or `l`
    Sym model = kNoSym;
    std::vector<std::string> caveats; // on the element
    // Why HSPICE rejects the line (`R1 1 0 rval rmod`), which is also the
    // reason of its value; empty when it does not
    std::string rejected;
};

// The reading of the R, C or L line `index` of the definition `holder`
RclReading read_rcl(const Database& db, DefId holder, std::size_t index);

// The model and the parameters of `reading` as answers show them, and in
// `why` the reasons that the line has no value or that HSPICE rejects it
std::vector<NameText> shown_params(const Database& db, const RclReading& reading,
                                   std::vector<std::string>& why);

// The model of the element `index` of `holder` as HSPICE reads the line:
// for an R, C or L line with a model word, the model of its reading
// (`R1 1 0 rval 0.004` has none when no `.model rval` is visible); else
// the model word of the line. kNoSym when it has none.
Sym elem_model(const Database& db, DefId holder, std::size_t index);

// The `.model` card `name` of the first run that is visible from the
// definition `def`: in it, in a definition that it is written inside, or
// at the top level, the nearest one. Null when there is none.
const ModelDef* visible_model(const Database& db, DefId def, Sym name);

// Whether the parameter `p` of an element line is written as `key=value`,
// not as a bare word
bool written_with_key(const Database& db, const ParamDef& p);

} // namespace spice::query
