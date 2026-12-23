// How the answers show what they name: definitions, places, element kinds,
// counted words, capped lists, and the line of a statement.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "spice/netlist.h"

namespace spice::query {

class Session;

// The qualified name (`outer>cell`), or `(top level)` for null
std::string def_name(const SubcktDef* def);

// The caveat of a subckt that is defined more than once (`def` is the last)
std::string duplicate_subckt(const SubcktDef& def);
// `file:line` of a line of the parse (Session::loc)
std::string loc_text(const Session& session, const SourceFile* file, std::uint32_t line);
// `at the top level`, or `in subckt `outer>cell``
std::string def_place(const SubcktDef* def);
// `resistor`, ..., `mosfet`, `instance` (an X line), else the first letter
// of the name in lower case (`e`), else `other`
std::string kind_name(RecordKind kind, std::string_view name);
// The type of a device in the totals: `kind_name` of a letter
std::string kind_name(RecordKind kind, char letter);

std::string ticked(std::string_view text);
const char* plural(std::size_t count, const char* one, const char* many);
// `2 X lines`: the count and the noun, plural when not 1
std::string counted(std::size_t count, const char* one, const char* many);

// Adds `more` after the caveats `caveats`
void append(std::vector<std::string>& caveats, std::vector<std::string> more);
// The same, without those that `caveats` has
void append_new(std::vector<std::string>& caveats, const std::vector<std::string>& more);

// The items, at most `max`, then ", and N more"
std::string capped_list(const std::vector<std::string>& items, std::size_t max);

// Keeps the first of the texts added, and says how many more there were
class Capped {
  public:
    explicit Capped(const char* what) : what_(what) {}
    void add(std::string text);
    // The first text, with the count of the others
    void add_to(std::vector<std::string>& caveats) const;

  private:
    const char* what_;
    std::string first_;
    std::size_t more_ = 0;
};

// The line of `text` that holds the byte `at`, without white space around
// it, cut to 120 characters (`...` added)
std::string line_at(std::string_view text, std::size_t at);

} // namespace spice::query
