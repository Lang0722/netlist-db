// The queries about definitions: the list with counts, one in detail, its
// text, and the X lines that instantiate it.
#pragma once

#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/model.h"

namespace spice::query {

// `find_def`, or a "not found" error that suggests close names (the qualified
// candidates when a nested name is ambiguous)
bool subckt_by_name(const Database& db, std::string_view name, DefId& id, QueryError& error);

// The definitions of the first run (nested ones and second definitions of a
// name too). `filter` keeps the qualified names that hold it (any case), or
// that match it as a glob when it has a `*` or `?`; empty keeps all.
bool list_subckts(const Database& db, std::string_view filter, SubcktSort sort, const Page& page,
                  Paged<SubcktRow>& answer, QueryError& error);

// One definition in detail, with a page of its element lines
bool subckt_info(const Database& db, std::string_view name, const Page& page, SubcktInfo& answer,
                 QueryError& error);

// In deck order
std::vector<ConnectStatement> connect_statements(const Database& db, DefId def);

// A page of the lines from `.subckt` to `.ends`, as written. The text stops at
// its last non-blank line, so a definition with no `.ends` stops before `.end`.
bool subckt_text(const Database& db, std::string_view name, const Page& page, SubcktText& answer,
                 QueryError& error);

// The X lines that bind to `name` on some path from the root, or in an
// unreached definition (checked as if at the top level: 0 copies)
bool instances_of(const Database& db, std::string_view name, const Page& page,
                  Paged<InstanceRef>& answer, QueryError& error);

} // namespace spice::query
