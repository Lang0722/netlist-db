// The cells in whose text a line of a file stands: a message of the parser has only this place, and
// a designer asks for the mistakes of a cell. It is the innermost `.subckt` around the line. A file
// that is included in a cell is a part of its text, so a line of such a file can stand in several
// cells.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "query/session.h"

namespace spice::view {

class LinesOfCells {
  public:
    explicit LinesOfCells(const query::Session& session);

    std::vector<const Subckt*> around(const query::Loc& line); // none: it is at the top level

  private:
    using Cells = std::vector<const Subckt*>;
    struct Place {
        const SourceFile* file;
        const Subckt* cell; // null: in no cell of this file
    };

    void find_includes(const SourceFile& file, const Scope& scope, const Subckt* cell);
    const Subckt* innermost(const SourceFile& file, const Scope& scope, std::uint32_t line);
    std::uint32_t last_line(const SourceFile& file, const Subckt& cell);
    // behind the first one, in the text of a cell or a file
    std::uint32_t lines_in(const void* of, std::string_view text);
    void add_includers(const SourceFile& file, Cells& cells,
                       std::unordered_set<const SourceFile*>& seen) const;

    const query::Session& session_;
    // by the path: the whole file, and its sections
    std::unordered_map<std::string, std::vector<const SourceFile*>> files_;
    // where each one is included
    std::unordered_map<const SourceFile*, std::vector<Place>> includers_;
    // of `lines_in` (a cell can have 100 MB, and as many messages)
    std::unordered_map<const void*, std::uint32_t> counts_;
};

} // namespace spice::view
