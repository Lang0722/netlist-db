// The diagnostics of a load, as the engine finds them, in this order:
//   - the title line of the top file (info);
//   - the diagnostics of the parse and of the netlist build, in netlist
//     order (netlist.h), each with the line of its statement;
//   - the notes of the files: `.prot` regions not parsed, `.end` in an
//     included file, lines after `.end` in the top file;
//   - `lib_overrides` that matched no `.lib` call;
//   - the hierarchy (hier/facts.h): X lines with no visible definition, then
//     the problems of the walk, those on the paths from the root first;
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
