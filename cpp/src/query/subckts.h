// The queries about definitions: the list of them with their counts, one
// in detail, the text of one, and the X lines that instantiate one. They
// read the model and the hierarchy (hier.h).
#pragma once

#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/model.h"

namespace spice::query {

// Sets `id` to the definition that `name` names (the rule of `find_def`).
// False with a "not found" error that suggests the close names, or the
// qualified names when a nested name is ambiguous.
bool subckt_by_name(const Database& db, std::string_view name, DefId& id, QueryError& error);

// The `.subckt` and `.macro` definitions of the first run (the nested
// ones and the second definitions of a name too), with their counts.
// `filter` keeps the qualified names that hold it, in any letter case, or
// that match it as a glob when it has a `*` or a `?`; an empty filter
// keeps all.
bool list_subckts(const Database& db, std::string_view filter, SubcktSort sort, const Page& page,
                  Paged<SubcktRow>& answer, QueryError& error);

// One definition: its ports, the defaults of its `.subckt` line, its
// parameters and functions, its devices by type, its X lines by the
// subckt that they call, its counts, its `.connect` statements, and a
// page of its element lines. `name` is the active top-level definition,
// else the one active nested definition with that name; `outer>cell`
// names a nested definition.
bool subckt_info(const Database& db, std::string_view name, const Page& page, SubcktInfo& answer,
                 QueryError& error);

// The `.connect` statements of the definition `def`, in the order of the
// deck (`summary` lists those of the top level)
std::vector<ConnectStatement> connect_statements(const Database& db, DefId def);

// The text of the subckt `name` as its file writes it, from its `.subckt`
// line to its `.ends` line, as a page of lines. The text stops at the
// line of its last byte that is not white space, so a definition with no
// `.ends` stops before the `.end` line.
bool subckt_text(const Database& db, std::string_view name, const Page& page, SubcktText& answer,
                 QueryError& error);

// The X lines that call the definition `name` on some instance path from
// the root, or in a definition that the root does not reach (as if that
// definition were instantiated at the top level: 0 copies): the
// definition that holds each, its overrides, its `m`, and the instances
// that it makes.
bool instances_of(const Database& db, std::string_view name, const Page& page,
                  Paged<InstanceRef>& answer, QueryError& error);

} // namespace spice::query
