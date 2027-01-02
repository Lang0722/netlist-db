// The instance paths that the answers name, read by the engine (hier/path.h):
// what stops a path, said in words, and the caveats of a reading.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "dspf/files.h"
#include "elab/circuit_names.h"
#include "hier/path.h"
#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

// False with `error` when the deck has no root and `path` is not empty (or
// wants an element).
bool has_root(const Session& session, std::string_view path, PathWant want, QueryError& error);

// Reads `path` from the root of `session`. False with `error` when it names
// nothing, or when the deck has no root and the path is not empty (or wants
// an element). A path that wants an element has one, or a parasitic line of a DSPF.
bool find_path(const Session& session, Readers& readers, std::string_view path, PathWant want,
               FoundPath& found, QueryError& error);

// What is wrong with `asked` where a path must name an instance, when `found` is a device, a
// parasitic one too; else empty. `tool` says what answers for a device.
std::string device_named(const FoundPath& found, std::string_view asked, const char* tool);

// Whether `found`, read from `asked`, is an instance with a scope of its own. False with `error`
// for a device, an X line that makes no instance, and the names that an included DSPF flattens.
bool is_scope(const FoundPath& found, std::string_view asked, QueryError& error);

// The calls that lead from the root of the circuit to the instance `path` (none for an empty path).
// False with `error` as `find_path` and `is_scope`. (Not inside Session::with_readers: this is.)
bool find_way(const Session& session, std::string_view path, Way& way, QueryError& error);

// Why PathFinder::find did not follow `asked`, in words. False.
bool path_error(dspf::DspfFiles& files, const PathError& e, std::string_view asked,
                QueryError& error);

// The level `level` of `found` as ChainStep::scope names it: empty for the
// top level, `(outer>cell)` for the root and its text parents, the instance
// path in lower case for an instance.
std::string scope_name(const FoundPath& found, std::size_t level);

// How `asked` was read: full names that several instances have, the element
// chosen among several that the path names, a reading through an included
// DSPF.
std::vector<std::string> reading_caveats(const FoundPath& found, std::string_view asked);

// The code of the diagnostic of `line`, which has an error (ElementLine::has_error)
std::string line_error(const ElementLine& line);

// What HSPICE rejects in the lines of the path, its element included: an error
// of the parser, a multiplier of zero or less, a name of more than one line, a
// subckt defined more than once.
std::vector<std::string> line_caveats(const FoundPath& found, Readers& readers);

// What the later runs change on the path: its definitions and the lines of
// the top level.
std::vector<std::string> path_alter_caveats(const Session& session, const FoundPath& found);

} // namespace spice::query
