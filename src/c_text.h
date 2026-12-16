// The texts of the C headers (spice/query.h, spice/editor.h) as the engine
// reads them: a `spice_str` as a string view, and the supply function of a
// caller as the `SupplyText` of the parser.
#pragma once

#include <string>
#include <string_view>
#include <utility>

#include "spice/parser.h"
#include "spice/query.h"

// Where a `spice_supply` function puts the text of a file
struct spice_supplied {
    spice::SuppliedText text;
};

namespace spice {

inline std::string_view view_of(spice_str text) {
    return text.size == 0 ? std::string_view() : std::string_view(text.text, text.size);
}

inline spice_str str_of(std::string_view text) { return {text.data(), text.size()}; }

// The function `supply` of a caller, called with `context`, as the parser
// asks for a text; empty for a null `supply`.
inline SupplyText supply_of(spice_supply supply, void* context) {
    if (supply == nullptr) return {};
    return [supply, context](const std::string& path, SuppliedText& supplied) {
        spice_supplied given;
        if (!supply(context, str_of(path), &given)) return false;
        supplied = std::move(given.text);
        return true;
    };
}

} // namespace spice
