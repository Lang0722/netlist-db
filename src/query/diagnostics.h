// The diagnostics of a load, in this order:
//   - about the lines of the deck, in reading order: the title line, the
//     problems of the parse and of the netlist build, the notes of the files
//     (`.prot` regions, lines after `.end`), the commands that no query reads,
//     the numbers of the analysis lines, the `.alter` blocks, models of one
//     name, the `.connect` statements, and the problems of the circuit
//     (spice/circuit.h): what HSPICE rejects where an instance reads it;
//   - `lib_overrides` that matched no `.lib` call;
//   - the DSPF files: the included ones, then those of `.option sim_dspf`.
// What HSPICE rejects is an error when an instance path from the root reaches
// the line, else a warning.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

// Every diagnostic of the load (Session::diagnostics keeps them)
std::vector<Diag> load_diagnostics(const Session& session);

// `error`, `warning` or `info`, in any letter case
bool read_level(std::string_view text, DiagLevel& level, QueryError& error);
const char* level_name(DiagLevel level);

// The diagnostics of `level` (null: of every level), in order
bool diagnostics(const Session& session, const DiagLevel* level, const Page& page,
                 Paged<DiagnosticRow>& answer, QueryError& error);

} // namespace spice::query
