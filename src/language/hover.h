// The answer `hover`: what an editor shows over a name, as Markdown. The
// statement that defines the name, with its file and line (for a pin of an X
// line, the port it connects); for a parameter or an element, its values on
// each instance path that the place is read in (values.h), as HSPICE gives
// them. The name of a parasitic line of an included DSPF, which the parser
// reads without it, names nothing, but the query session reads the line: its
// hover gives the values of its element.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "editor/places.h"
#include "language/answers.h"

namespace spice::language {

// The most lines of a statement that a hover shows
constexpr std::size_t kMaxStatementLines = 12;
// The most parameters of an element that a hover lists
constexpr std::size_t kMaxParams = 12;
// The most caveats of a value that a hover gives
constexpr std::size_t kMaxCaveats = 2;
// The most characters of the text of a definition in a value line
constexpr std::size_t kMaxSource = 60;

struct Hover {
    std::optional<Waits> waits;
    bool found = false;
    std::string text;
};

// At `at` (a place as written) of the document of `documents[0]`: the
// document in each deck that holds it (a file of it, any offset), its own
// deck first
Hover hover(const std::vector<Place>& documents, editor::TextPlace at, bool wait);

// The statement of `text` that holds byte `offset`: its line and the `+`
// lines after it, at most kMaxStatementLines of them, without the blank and
// comment lines between them. For a place on a `+` line, the first line of
// the statement comes first (which statement it is: `.subckt inv a y` for a
// parameter on a later line), with a mark for the lines left out between.
std::string statement_at(std::string_view text, std::size_t offset);

} // namespace spice::language
