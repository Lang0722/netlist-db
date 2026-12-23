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
constexpr Names kBjtNames = {1, "area"};
constexpr Names kJfetNames = {1, "area"};
constexpr Names kDiodeNames = {2, "area pj"};

Diagnostic io(std::string_view path, std::string_view reason);
Diagnostic no_lib_section(std::string_view path, std::string_view section);
Diagnostic syntax();
Diagnostic unknown_command(std::string_view command);
Diagnostic orphan_continuation();
Diagnostic unsupported(std::string message);
// `form`: the keyword of an E, F, G or H line that is not read (`LAPLACE`)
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
// command), the rest of the file. `is_ignored`: HSPICE reads none of its lines
Diagnostic unread_block(std::string_view command, std::size_t lines, bool is_ignored);
Diagnostic unread_block_no_end(std::string_view command, std::string_view closing);
// `command`: `tran`, `dc`, `ac` or `op`
Diagnostic unread_analysis(std::string_view command);
// An output line that HSPICE ignores: all of it, from `word` on, or the one output
// `function`, a word with no parentheses
Diagnostic unread_output(std::string_view command);
Diagnostic ignored_outputs(std::string_view command, std::string_view word);
Diagnostic output_without_name(std::string_view function);
// `word`: the first one that does not read, empty at the end of the line
Diagnostic unread_measure(std::string_view word);
Diagnostic nesting_too_deep(std::string_view keyword, std::string_view subckt, std::size_t limit);
Diagnostic plus_after_title();
// A fault of a value, not `None` or `TextAfter`. `output`: of a `.print` or
// `.probe` line.
Diagnostic value_fault(Value::Fault fault, bool output);

Diagnostic word_alone(std::string_view word);

// The `element` of the functions below is the article and the noun that
// the message prints: `a MOSFET`, `a resistor`, `an inductor`.

// `want`: `3 to 7`
Diagnostic node_count(std::string_view element, std::string_view want, std::size_t found);
Diagnostic no_model(std::string_view element);
Diagnostic no_subckt_name();
// The line has no `key=`, which it needs
Diagnostic missing_key(std::string_view element, std::string_view key);
// A line of the letter A, O, Y or Z
Diagnostic unknown_element(std::string_view name);
// `after`: `its model name` or `its value`
Diagnostic too_many_values(std::string_view element, std::size_t found, Names names,
                           std::string_view after);
// `or_number`: the place can also hold a number
Diagnostic digit_first_model(std::string_view element, std::string_view name, bool or_number);
Diagnostic bad_source(std::string_view element, std::string_view what);
// A K or L line whose inductors do not fit its numbers
Diagnostic bad_inductors(std::string_view element, std::string_view what);
// `key`: `r`, `c` or `l`
Diagnostic no_value(std::string_view element, std::string_view key);
Diagnostic bad_value(std::string_view element);
// A `.connect` line with `names` node names and nothing else (not two), or,
// with `then_other_word`, with a word that is not a node name after them.
Diagnostic connect_nodes(std::size_t names, bool then_other_word);
Diagnostic param_no_value(std::string_view name);
Diagnostic reserved_name(std::string_view name);
// `.param name()=...` (deck `func_zero_args`)
Diagnostic func_no_args(std::string_view name);
// Of the `.data` block `name`
Diagnostic data_value(std::string_view name);
Diagnostic data_rows(std::string_view name, std::size_t values, std::size_t params);
// `last`: the last time point, as written (deck `pwl_r_param_last`), or the last value of
// a `pl`, which writes each value first (deck `v_pl_odd`)
Diagnostic pwl_odd_values(std::size_t count, std::string_view last, bool value_first);
// `repeat`: the repeat time in seconds; `last`: the last time point, as written
// (deck `pwl_repeat_key_only`)
Diagnostic pwl_repeat_dropped(std::string_view repeat, std::string_view last);

// The diagnostics of the netlist build.

// AnalysisInSubckt, or TempInSubckt for the command `temp`
Diagnostic analysis_in_subckt(std::string_view command);

// `keyword`: `elseif`, `else` or `endif`
Diagnostic stray_cond(std::string_view keyword);
// `keyword`: `elseif` or `else`
Diagnostic after_else(std::string_view keyword);
Diagnostic missing_endif();
Diagnostic duplicate_port(std::string_view port, std::string_view subckt);
// DuplicateSubckt, DuplicateModel or DuplicateData: `line` of `file` has the first definition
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
