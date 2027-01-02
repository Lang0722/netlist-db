// The answers as the protocol writes them: the one place that knows the JSON
// of a position, a range, a location, a diagnostic, a symbol, a fold or an
// entry of the call tree. The engine gives the answers about names as texts of
// the files of a deck (a file and its bytes).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "editor/document.h"
#include "language/calls.h"
#include "language/folds.h"
#include "language/highlights.h"
#include "language/hints.h"
#include "lsp/columns.h"
#include "lsp/deck.h"
#include "query/json.h"
#include "query/json_value.h"
#include "spice/span.h"

namespace spice::lsp {

using query::Value;

using query::JsonWriter;

// The position that `value` writes; false when it is none
bool position_of(const Value& value, Position& position);

// The range of the bytes `start` to `end` of file `file`
void write_range(JsonWriter& json, const Deck& deck, std::uint32_t file, std::size_t start,
                 std::size_t end);
// The `Location` of `span` of file `file`
void write_location(JsonWriter& json, const Deck& deck, std::uint32_t file, Span span);

// The notification that publishes `faults` (of the parse of `deck`) as the
// diagnostics of the document `uri`
std::string publish_diagnostics(std::string_view uri, const Deck* deck,
                                const std::vector<const editor::Fault*>& faults);

// The outline of `deck`, the engine's, as `DocumentSymbol`s: each entry with
// the entries inside it as its children
void write_outline(JsonWriter& json, const Deck& deck);

void write_fold(JsonWriter& json, const language::Fold& fold);

// The `CallHierarchyItem` of `item`. Its `data` says which deck it is of (the
// URI of the document of the deck) and what it stands for, so that a later
// request about the item finds its cell again.
void write_call_item(JsonWriter& json, const Deck& deck, const language::CallItem& item);

// A `CallHierarchyIncomingCall` (`end`: `from`) or a
// `CallHierarchyOutgoingCall` (`to`): `holder` is the file of the entry that
// holds the X lines.
void write_call(JsonWriter& json, const Deck& deck, const language::Call& call,
                std::string_view end, std::uint32_t holder);

// The `DocumentHighlight` of `mark`: where the name is defined, the editor
// marks it as written, else as a use.
void write_highlight(JsonWriter& json, const Deck& deck, const language::Highlight& mark);

// The `TypeHierarchyItem` that stands for a net: its name, what `detail` says
// of it, and the word `span` of file `file` that names it. `is_net`: the
// entry is a net (not the count of the entries left out); its `data` says
// which deck it is of.
void write_net_item(JsonWriter& json, const Deck& deck, std::string_view name,
                    std::string_view detail, std::uint32_t file, Span span, bool is_net);

// A hover with the Markdown text `text`
void write_hover(JsonWriter& json, std::string_view text);

// The `InlayHint` of `hint`: a value after its text, a port name before its
// node (as the name of a parameter before an argument).
void write_inlay_hint(JsonWriter& json, const Deck& deck, const language::Hint& hint);

// What the server can do, as the result of `initialize`
void write_capabilities(JsonWriter& json, bool inlay_hints);

} // namespace spice::lsp
