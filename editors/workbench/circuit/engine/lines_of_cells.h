// The cells in whose text a line of a file stands: a message of the parser has only this place, and a designer asks for the
// mistakes of a cell. It is the innermost `.subckt` around the line. A file that is included in a cell is a part of its text, so
// a line of such a file can stand in several cells.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "query/session.h"

namespace view {

class LinesOfCells {
  public:
    explicit LinesOfCells(const spice::query::Session& session);

    std::vector<const spice::Subckt*> around(const spice::query::Loc& line); // none: it is at the top level

  private:
    using Cells = std::vector<const spice::Subckt*>;
    struct Place { const spice::SourceFile* file; const spice::Subckt* cell; }; // null: in no cell of this file

    void find_includes(const spice::SourceFile& file, const spice::Scope& scope, const spice::Subckt* cell);
    const spice::Subckt* innermost(const spice::SourceFile& file, const spice::Scope& scope, std::uint32_t line);
    std::uint32_t last_line(const spice::SourceFile& file, const spice::Subckt& cell);
    std::uint32_t lines_in(const void* of, std::string_view text); // behind the first one, in the text of a cell or a file
    void add_includers(const spice::SourceFile& file, Cells& cells, std::unordered_set<const spice::SourceFile*>& seen) const;

    const spice::query::Session& session_;
    std::unordered_map<std::string, std::vector<const spice::SourceFile*>> files_; // by the path: the whole file, and its sections
    std::unordered_map<const spice::SourceFile*, std::vector<Place>> includers_;   // where each one is included
    std::unordered_map<const void*, std::uint32_t> counts_; // of `lines_in` (a cell can have 100 MB, and as many messages)
};

} // namespace view
