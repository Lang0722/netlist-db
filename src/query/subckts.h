// The answers about definitions: the list with their counts, one in detail
// (as written: every `.if` branch), and its text. The counts are the
// hierarchy facts (elab/facts.h): copies from the root, `X` lines bound on the
// paths from the root, or where an unreached definition is written.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

// The copies of a definition, or why there is no number
struct CopiesShown {
    bool has_count = false;
    std::uint64_t count = 0;
    std::string note; // why no number, or a caveat on it; empty when none
};
CopiesShown copies_of(const Session& session, const SubcktDef& def);

// Why the circuit does not have all the instances of the deck; empty when it
// has them
std::string open_end(const Session& session);

// The definitions of the first run (nested ones too). `filter` keeps the
// qualified names that hold it (any case), or that match it as a glob when it
// has a `*` or `?`; empty keeps all.
bool list_subckts(const Session& session, std::string_view filter, SubcktSort sort,
                  const Page& page, Paged<SubcktRow>& answer, QueryError& error);

// One definition in detail, with a page of its element lines
bool subckt_info(const Session& session, std::string_view name, const Page& page,
                 SubcktInfo& answer, QueryError& error);

// A page of the lines from `.subckt` to `.ends`, as written. The text stops at
// its last non-blank line, so a definition with no `.ends` stops before `.end`.
bool subckt_text(const Session& session, std::string_view name, const Page& page,
                 SubcktText& answer, QueryError& error);

// The `.connect` statements of `def` (null: the top level, with those of the
// `.alter` runs), as written
std::vector<ConnectStatement> connect_statements(const Session& session, const SubcktDef* def);

// The value of a `key=value` item as written, on one line. `quoted`: the text
// is inside quotes (Value::quoted), so a `$` in it starts no comment.
std::string one_line(std::string_view text, bool quoted);

} // namespace spice::query
