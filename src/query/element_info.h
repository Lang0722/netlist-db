// The query `element_info`: one element by its instance path, as its line
// writes it (type, pins and nets, model, binding, parameters), with the
// caveats of its path and the nets that `.connect` joins its pins to.
#pragma once

#include <string_view>

#include "query/answers.h"
#include "query/model.h"

namespace spice::query {

// One element (a device or an X line) by its instance path from the root
// (`x1.x2.m3`, in any letter case): its type, the definition that holds
// it, its pins and their nets, its model, the definition that an X line
// binds to on this path, and its parameters as written.
bool element_info(const Database& db, std::string_view path, ElementInfo& answer,
                  QueryError& error);

} // namespace spice::query
