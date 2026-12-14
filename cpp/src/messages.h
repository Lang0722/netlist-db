// The diagnostics of the parser: one function for each kind, which gives
// the Diagnostic with its message. This is the one place where the wording
// lives; the texts are those of the Rust parser (`src/err.rs`), so both
// report a deck with the same words.
//
// A function here sets the kind and the message. The parser adds the
// place: `pos` when the diagnostic is recorded, and `at` when it is about
// one word.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "spice/diagnostic.h"

namespace spice {
namespace messages {

// The names of the numbers that can follow a model name or a value, in
// order: how many they are, and their text for a message.
struct Names {
    std::size_t count;
    std::string_view text;
};
constexpr Names kRclNames = {2, "tc1 tc2"};
constexpr Names kBjtNames = {1, "area"};
constexpr Names kDiodeNames = {2, "area pj"};
// A MOSFET line reads any number of values (`l w ad as pd ps nrd nrs`
// are the first ones), so it has no list to check.
constexpr Names kNoNames = {0, ""};

Diagnostic io(std::string_view system_message);
Diagnostic no_lib_section(std::string_view path, std::string_view section);
Diagnostic syntax();
Diagnostic unknown_command(std::string_view command);
Diagnostic orphan_continuation();
Diagnostic unsupported(std::string message);
Diagnostic non_hspice(std::string message);
Diagnostic encrypted(std::size_t lines);
Diagnostic encoding(std::uint32_t first_line);
Diagnostic lone_cr(std::uint32_t line);
Diagnostic title_is_element();
// `keyword`: `ends` or `eom`
Diagnostic stray_ends(std::string_view keyword);
// `keyword`: `subckt` or `macro`
Diagnostic missing_ends(std::string_view keyword, std::string_view subckt);
Diagnostic trailing_text();
Diagnostic alter_in_subckt();
Diagnostic missing_unprot();
Diagnostic nesting_too_deep(std::string_view keyword, std::string_view subckt, std::size_t limit);
Diagnostic plus_after_title();
Diagnostic line_in_quotes();

// The `element` of the functions below is the article and the noun that
// the message prints: `a MOSFET`, `a resistor`, `an inductor`.
constexpr std::string_view kAnInductor = "an inductor";

// `want`: `3 to 7`
Diagnostic node_count(std::string_view element, std::string_view want, std::size_t found);
Diagnostic no_model(std::string_view element);
Diagnostic no_subckt_name();
// `after`: `its model name` or `its value`
Diagnostic too_many_values(std::string_view element, std::size_t found, Names names,
                           std::string_view after);
// `what`: what HSPICE does with the line
Diagnostic value_then_model(std::string_view element, std::string_view model,
                            std::string_view what);
Diagnostic bad_positional(std::string_view element, std::string_view token, Names names);
// `or_number`: the place can also hold a number. `after_value`: the place
// is right after the value of an R, C or L line, with no model name before.
Diagnostic digit_first_model(std::string_view element, std::string_view name, bool or_number,
                             bool after_value);
Diagnostic not_model_name(std::string_view element, std::string_view token, bool digit_first);
Diagnostic bad_source(std::string_view element, std::string_view what);
// `key`: `r`, `c` or `l`
Diagnostic no_value(std::string_view element, std::string_view key);
Diagnostic bad_value(std::string_view element);
// A `.connect` line with `names` node names and nothing else (not two), or,
// with `then_other_word`, with a word that is not a node name after them.
Diagnostic connect_nodes(std::size_t names, bool then_other_word);
Diagnostic param_no_value(std::string_view name);

// --- the diagnostics of the netlist build (src/netlist/build.cc)

// `keyword`: `elseif`, `else` or `endif`
Diagnostic stray_cond(std::string_view keyword);
// `keyword`: `elseif` or `else`
Diagnostic after_else(std::string_view keyword);
Diagnostic missing_endif();
Diagnostic duplicate_subckt(std::string_view name);
Diagnostic include_chain_too_long(std::size_t limit);
Diagnostic includes_too_big();
// `chain`: the files of the cycle, from the file that is included again
Diagnostic circular_include(std::string_view chain);

} // namespace messages
} // namespace spice
