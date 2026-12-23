// The diagnostics of a load, in this order:
//   - about what the load reads, in reading order, each with the line of its
//     statement: the title line, the problems of the parse and of the netlist
//     build, the notes of the files (`.prot` regions, lines after `.end`),
//     `lib_overrides` that matched no `.lib` call, values with a fault, the
//     commands, the `.alter` blocks, models of one name, the `.connect`
//     statements, the M lines with too many nodes;
//   - about the lines on instance paths: multipliers, names given twice, X
//     lines without an instance, the other problems of the walk
//     (hier/facts.h), values that HSPICE rejects;
//   - the DSPF files: the included ones, then those of `.option sim_dspf`.
// On a path from the root, what HSPICE rejects is an error; in a definition
// that no path reaches, a warning.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "elab/card_finder.h"
#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

// Why an X line that calls a name with no visible subckt definition can
// still run: a `.model` of a type HSPICE does not have or an `.hdl` line can
// make it a Verilog-A module; a `.prot` region, which is not parsed, can
// define the subckt (golden `prot_subckt`)
class UnresolvedEscape {
  public:
    enum class Kind { None, ModelType, Hdl, Protected };

    explicit UnresolvedEscape(const Session& session);
    // ModelType: `type` is the type of the `.model` card
    Kind of(const HierFacts::XLine& x, std::string& type);

  private:
    const Session& session_;
    bool hdl_ = false;
    CardFinder cards_;
};

// Every diagnostic of the load (Session::diagnostics keeps them)
std::vector<Diag> load_diagnostics(const Session& session);

// `error`, `warning` or `info`, in any letter case
bool read_level(std::string_view text, DiagLevel& level, QueryError& error);
const char* level_name(DiagLevel level);

// The diagnostics of `level` (null: of every level), in order
bool diagnostics(const Session& session, const DiagLevel* level, const Page& page,
                 Paged<DiagnosticRow>& answer, QueryError& error);

} // namespace spice::query
