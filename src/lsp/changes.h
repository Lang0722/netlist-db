// The text of a document after the changes that the editor made in it.
#pragma once

#include <string>
#include <vector>

#include "query/json_value.h"

namespace spice::lsp {

using query::Value;

// `text` after `changes`, the `contentChanges` of a `didChange` notification:
// each one replaces a range of the text that the ones before it left, or the
// whole text when it has no range.
std::string changed_text(const std::string& text, const std::vector<Value>& changes);

} // namespace spice::lsp
