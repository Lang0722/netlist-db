// The diagnostics of the parser, one function per kind: the one place where
// the wording lives. A function sets the kind and the message; the caller
// adds the place (`pos`, and `at` for a diagnostic about one word).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "spice/diagnostic.h"
#include "spice/tree.h"

namespace spice {
namespace messages {

// The names of the numbers that can follow a model name or a value, in order.
struct Names {
    std::size_t count;
    std::string_view text;
};
constexpr Names kRclNames = {2, "tc1 tc2"};
constexpr Names kBjtNames = {1, "area"};
constexpr Names kDiodeNames = {2, "area pj"};

Diagnostic io(std::string_view path, std::string_view reason);
Diagnostic no_lib_section(std::string_view path, std::string_view section);
Diagnostic syntax();
Diagnostic unknown_command(std::string_view command);
Diagnostic orphan_continuation();
Diagnostic unsupported(std::string message);
// `form`: the keyword of an E, F, G or H line that is not read (`LAPLACE`)
Diagnostic unsupported_source(std::string_view form);
Diagnostic non_hspice(std::string message);
Diagnostic encrypted(std::size_t lines);
// Of the text of a whole file: the place is the first line it is about
Diagnostic encoding();
Diagnostic lone_cr();
Diagnostic semicolon();
// `keyword`: `ends` or `eom`
Diagnostic stray_ends(std::string_view keyword);
// `keyword`: `subckt` or `macro`
Diagnostic missing_ends(std::string_view keyword, std::string_view subckt);
Diagnostic trailing_text();
Diagnostic alter_in_subckt();
// An `.alter` line in a file that an `.include` reads into a `.subckt` body
Diagnostic alter_in_included_subckt();
Diagnostic missing_unprot();
// `.variation` ... `.end_variation` or `.control` ... `.endc`, kept as text:
// `lines` lines with its closing line; with no closing line (`closing` is its
// command), the rest of the file
Diagnostic unread_block(std::string_view command, std::size_t lines);
Diagnostic unread_block_no_end(std::string_view command, std::string_view closing);
// `command`: `tran`, `dc`, `ac` or `op`
Diagnostic unread_analysis(std::string_view command);
Diagnostic nesting_too_deep(std::string_view keyword, std::string_view subckt, std::size_t limit);
Diagnostic plus_after_title();
// A fault of a value, not `None` or `TextAfter`. `output`: of a `.print` or
// `.probe` line.
Diagnostic value_fault(Value::Fault fault, bool output);

// The `element` of the functions below is the article and the noun that
// the message prints: `a MOSFET`, `a resistor`, `an inductor`.

// `want`: `3 to 7`
Diagnostic node_count(std::string_view element, std::string_view want, std::size_t found);
Diagnostic no_model(std::string_view element);
Diagnostic no_subckt_name();
// `after`: `its model name` or `its value`
Diagnostic too_many_values(std::string_view element, std::size_t found, Names names,
                           std::string_view after);
Diagnostic value_then_model(std::string_view element, std::string_view model);
Diagnostic bad_positional(std::string_view element, std::string_view token, Names names);
// `or_number`: the place can also hold a number
Diagnostic digit_first_model(std::string_view element, std::string_view name, bool or_number);
// Right after the value of an R, C or L line, with no model name before.
// `model_first`: the line is "model, then value" only (R and C)
Diagnostic digit_after_value(std::string_view element, std::string_view name, bool model_first);
Diagnostic not_model_name(std::string_view element, std::string_view token, bool model_first,
                          bool digit_first);
Diagnostic bad_source(std::string_view element, std::string_view what);
// `key`: `r`, `c` or `l`
Diagnostic no_value(std::string_view element, std::string_view key);
Diagnostic bad_value(std::string_view element);
// A `.connect` line with `names` node names and nothing else (not two), or,
// with `then_other_word`, with a word that is not a node name after them.
Diagnostic connect_nodes(std::size_t names, bool then_other_word);
Diagnostic param_no_value(std::string_view name);
// `.param name()=...` (golden `func_zero_args`)
Diagnostic func_no_args(std::string_view name);
// `last`: the last time point, as written (golden `pwl_r_param_last`)
Diagnostic pwl_odd_values(std::size_t count, std::string_view last);
// `repeat`: the repeat time in seconds; `last`: the last time point, as
// written (golden `pwl_repeat_key_only`)
Diagnostic pwl_repeat_dropped(std::string_view repeat, std::string_view last);

// The diagnostics of the netlist build.

// `keyword`: `elseif`, `else` or `endif`
Diagnostic stray_cond(std::string_view keyword);
// `keyword`: `elseif` or `else`
Diagnostic after_else(std::string_view keyword);
Diagnostic missing_endif();
Diagnostic duplicate_port(std::string_view port, std::string_view subckt);
// DuplicateSubckt or DuplicateModel: `line` of `file` has the first definition
// of `name`. `file` is empty for the file of this one, and `line` is 0 when it
// is the same definition, of a file that is read twice.
Diagnostic duplicate_definition(DiagnosticKind kind, std::string_view name, std::uint32_t line,
                                std::string_view file);
Diagnostic include_chain_too_long(std::size_t limit);
Diagnostic includes_too_big();
// `chain`: the files of the cycle, from the file that is included again
Diagnostic circular_include(std::string_view chain);

} // namespace messages
} // namespace spice
