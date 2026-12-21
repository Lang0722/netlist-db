#include "messages.h"

#include <initializer_list>

namespace spice {

Severity Diagnostic::severity() const {
    switch (kind) {
    case DiagnosticKind::Io:
    case DiagnosticKind::NoLibSection:
    case DiagnosticKind::Unsupported:
    case DiagnosticKind::IncludeLimit:
    case DiagnosticKind::CircularInclude:
    case DiagnosticKind::FuncNoArgs:
        return Severity::Error;
    case DiagnosticKind::Unknown:
    case DiagnosticKind::DuplicateSubckt:
    case DiagnosticKind::NonHspice:
    case DiagnosticKind::Encrypted:
    case DiagnosticKind::UnreadBlock:
    case DiagnosticKind::Encoding:
    case DiagnosticKind::LoneCr:
    case DiagnosticKind::TitleIsElement:
    case DiagnosticKind::ParamNoValue:
    case DiagnosticKind::PwlOddValues:
    case DiagnosticKind::PwlRepeatDropped:
        return Severity::Warning;
    default:
        return Severity::SyntaxError;
    }
}

const char* kind_name(DiagnosticKind kind) {
    switch (kind) {
    case DiagnosticKind::Io: return "IO";
    case DiagnosticKind::NoLibSection: return "NoLibSection";
    case DiagnosticKind::Syntax: return "Syntax";
    case DiagnosticKind::Unknown: return "Unknown";
    case DiagnosticKind::OrphanContinuation: return "OrphanContinuation";
    case DiagnosticKind::Unsupported: return "Unsupported";
    case DiagnosticKind::NonHspice: return "NonHspice";
    case DiagnosticKind::Encrypted: return "Encrypted";
    case DiagnosticKind::UnreadBlock: return "UnreadBlock";
    case DiagnosticKind::Encoding: return "Encoding";
    case DiagnosticKind::LoneCr: return "LoneCr";
    case DiagnosticKind::TitleIsElement: return "TitleIsElement";
    case DiagnosticKind::StrayEnds: return "StrayEnds";
    case DiagnosticKind::MissingEnds: return "MissingEnds";
    case DiagnosticKind::TrailingText: return "TrailingText";
    case DiagnosticKind::AlterInSubckt: return "AlterInSubckt";
    case DiagnosticKind::MissingUnprot: return "MissingUnprot";
    case DiagnosticKind::NestingTooDeep: return "NestingTooDeep";
    case DiagnosticKind::PlusAfterTitle: return "PlusAfterTitle";
    case DiagnosticKind::LineInQuotes: return "LineInQuotes";
    case DiagnosticKind::NodeCount: return "NodeCount";
    case DiagnosticKind::NoModel: return "NoModel";
    case DiagnosticKind::NoSubcktName: return "NoSubcktName";
    case DiagnosticKind::TooManyValues: return "TooManyValues";
    case DiagnosticKind::ValueThenModel: return "ValueThenModel";
    case DiagnosticKind::BadPositional: return "BadPositional";
    case DiagnosticKind::DigitFirstModel: return "DigitFirstModel";
    case DiagnosticKind::NotModelName:
    case DiagnosticKind::NotModelNameDigit:
        return "NotModelName";
    case DiagnosticKind::BadSource: return "BadSource";
    case DiagnosticKind::NoValue: return "NoValue";
    case DiagnosticKind::BadValue: return "BadValue";
    case DiagnosticKind::ConnectNodes: return "ConnectNodes";
    case DiagnosticKind::ParamNoValue: return "ParamNoValue";
    case DiagnosticKind::FuncNoArgs: return "FuncNoArgs";
    case DiagnosticKind::PwlOddValues: return "PwlOddValues";
    case DiagnosticKind::PwlRepeatDropped: return "PwlRepeatDropped";
    case DiagnosticKind::StrayCond: return "StrayCond";
    case DiagnosticKind::AfterElse: return "AfterElse";
    case DiagnosticKind::MissingEndif: return "MissingEndif";
    case DiagnosticKind::DuplicateSubckt: return "DuplicateSubckt";
    case DiagnosticKind::IncludeLimit: return "IncludeLimit";
    case DiagnosticKind::CircularInclude: return "CircularInclude";
    }
    return "?";
}

namespace messages {

namespace {

using std::string;
using std::string_view;

Diagnostic make(DiagnosticKind kind, string message) {
    Diagnostic d;
    d.kind = kind;
    d.message = std::move(message);
    return d;
}

// The parts, one after the other, as one text.
string join(std::initializer_list<string_view> parts) {
    string out;
    for (string_view part : parts) out.append(part);
    return out;
}

// Whether the R, C or L line of `element` reads its value before its model
// name: L reads "model, then value" and "value, then model", R and C only
// "model, then value".
bool reads_value_first(string_view element) { return element == kAnInductor; }

// `no node name`, `one node name`, `3 node names`
string node_names(std::size_t n) {
    if (n == 0) return "no node name";
    if (n == 1) return "one node name";
    return std::to_string(n) + " node names";
}

} // namespace

Diagnostic io(string_view system_message) {
    return make(DiagnosticKind::Io, string(system_message));
}

Diagnostic no_lib_section(string_view path, string_view section) {
    return make(DiagnosticKind::NoLibSection,
                join({"Can NOT find section [", section, "] in file ", path}));
}

Diagnostic syntax() { return make(DiagnosticKind::Syntax, "Syntax error"); }

Diagnostic unknown_command(string_view command) {
    return make(DiagnosticKind::Unknown, join({"Unknown command `", command, "`, kept as-is"}));
}

Diagnostic orphan_continuation() {
    return make(DiagnosticKind::OrphanContinuation, "Continuation line without a statement");
}

Diagnostic unsupported(string message) {
    return make(DiagnosticKind::Unsupported, std::move(message));
}

Diagnostic non_hspice(string message) {
    return make(DiagnosticKind::NonHspice, std::move(message));
}

Diagnostic encrypted(std::size_t lines) {
    return make(DiagnosticKind::Encrypted,
                join({"Encrypted block of ", std::to_string(lines), " line(s) skipped"}));
}

Diagnostic encoding(std::uint32_t first_line) {
    return make(DiagnosticKind::Encoding,
                join({"The file is not valid UTF-8: each byte that is not UTF-8 was read as a "
                      "private character (the first one on line ",
                      std::to_string(first_line), ")"}));
}

Diagnostic lone_cr(std::uint32_t line) {
    return make(DiagnosticKind::LoneCr,
                join({"Lone CR line ends were read as line ends (the first one ends line ",
                      std::to_string(line),
                      "). HSPICE on Windows reads a lone CR as a space: to it these lines are "
                      "one line, and a file with only CR line ends is one title line"}));
}

Diagnostic title_is_element() {
    return make(DiagnosticKind::TitleIsElement, "The title line is also an element");
}

Diagnostic stray_ends(string_view keyword) {
    return make(DiagnosticKind::StrayEnds,
                join({"`.", keyword, "` without an open `.subckt` or `.macro`"}));
}

Diagnostic missing_ends(string_view keyword, string_view subckt) {
    string_view end_keyword = keyword == "macro" ? "eom" : "ends";
    return make(DiagnosticKind::MissingEnds,
                join({"`.", keyword, " ", subckt, "` has no `.", end_keyword, "`"}));
}

Diagnostic trailing_text() {
    return make(DiagnosticKind::TrailingText, "text after the end of the statement");
}

Diagnostic alter_in_subckt() {
    return make(DiagnosticKind::AlterInSubckt, "`.alter` inside a `.subckt`");
}

Diagnostic alter_in_included_subckt() {
    return make(DiagnosticKind::AlterInSubckt,
                "`.alter` in a file that an `.include` reads into a `.subckt` body: `.alter` "
                "belongs at the top level of the deck, and the lines after it in the file are "
                "not read");
}

Diagnostic missing_unprot() {
    return make(DiagnosticKind::MissingUnprot, "`.prot` has no `.unprot`");
}

Diagnostic unread_block(string_view command, std::size_t lines) {
    return make(DiagnosticKind::UnreadBlock,
                join({"`.", command, "` block of ", std::to_string(lines),
                      " line(s) is not read yet: its statements are skipped"}));
}

Diagnostic unread_block_no_end(string_view command) {
    return make(DiagnosticKind::Unsupported,
                join({"`.", command, "` has no `.end_", command,
                      "`: it is not read yet, and the rest of the file is skipped"}));
}

Diagnostic nesting_too_deep(string_view keyword, string_view subckt, std::size_t limit) {
    return make(DiagnosticKind::NestingTooDeep,
                join({"`.", keyword, " ", subckt, "` is nested deeper than ",
                      std::to_string(limit), " levels: its definition is skipped"}));
}

Diagnostic plus_after_title() {
    return make(DiagnosticKind::PlusAfterTitle,
                "a `+` line right after the title line: HSPICE rejects the deck");
}

Diagnostic line_in_quotes() {
    return make(DiagnosticKind::LineInQuotes,
                "a line inside quotes is not a `+` line (a comment line or a blank line): "
                "HSPICE rejects the deck");
}

Diagnostic node_count(string_view element, string_view want, std::size_t found) {
    return make(DiagnosticKind::NodeCount,
                join({element, " needs ", want, " nodes before its model name, but this line has ",
                      std::to_string(found)}));
}

Diagnostic no_model(string_view element) {
    return make(DiagnosticKind::NoModel, join({element, " line has no model name"}));
}

Diagnostic no_subckt_name() {
    return make(DiagnosticKind::NoSubcktName, "an `X` line has no subcircuit name");
}

Diagnostic too_many_values(string_view element, std::size_t found, Names names,
                           string_view after) {
    return make(DiagnosticKind::TooManyValues,
                join({element, " line has ", std::to_string(found), " numbers after ", after,
                      ", but at most ", std::to_string(names.count), " ",
                      names.count == 1 ? "is" : "are", " read (", names.text, ")"}));
}

Diagnostic value_then_model(string_view element, string_view model, string_view what) {
    return make(DiagnosticKind::ValueThenModel,
                join({element, " line has a value and then a model name (`", model, "`): HSPICE ",
                      what, ". Write the model name first"}));
}

Diagnostic bad_positional(string_view element, string_view token, Names names) {
    return make(DiagnosticKind::BadPositional,
                join({element, " line has `", token,
                      "` after its value, where only numbers or quoted expressions (",
                      names.text, ") and `key=value` parameters may follow"}));
}

Diagnostic digit_first_model(string_view element, string_view name, bool or_number,
                             bool after_value) {
    string_view place;
    if (!after_value) {
        place = "in the place of its model name: HSPICE rejects a model name that starts with a "
                "digit";
    } else if (reads_value_first(element)) {
        place = "right after its value, with no model name before it: L takes \"value, then "
                "model\" there, and HSPICE rejects a model name that starts with a digit";
    } else {
        place = "right after its value, with no model name before it: R and C take \"model, then "
                "value\", so it is not a model name. Right after a value with no model name "
                "before it, the place of `tc1`, a number has no letters after its scale (`2u`, "
                "not `2umos`). After a model name and a value, the letters after a number are "
                "ignored";
    }
    bool number_note = or_number && (!after_value || reads_value_first(element));
    return make(DiagnosticKind::DigitFirstModel,
                join({element, " line has `", name, "` ", place,
                      number_note ? " (a number in this place has no letters after its scale: "
                                    "`2u`, not `2umos`)"
                                  : ""}));
}

Diagnostic not_model_name(string_view element, string_view token, bool digit_first) {
    return make(
        digit_first ? DiagnosticKind::NotModelNameDigit : DiagnosticKind::NotModelName,
        join({element, " line has `", token, "` before its value: ",
              reads_value_first(element) ? "L takes \"model, then value\" or \"value, then model\""
                                         : "R and C take \"model, then value\"",
              ", so `", token, "` is in the place of a model name, ",
              digit_first
                  ? "and HSPICE rejects a model name that starts with a digit. If it is the "
                    "value, write it as one number with no letters after its scale (`10p`, not "
                    "`10pF`)"
                  : "but a model name has only letters, digits, `_`, `.` and `:`. If it is the "
                    "value, write it in quotes (`'...'`)"}));
}

Diagnostic bad_source(string_view element, string_view what) {
    return make(DiagnosticKind::BadSource, join({element, " line: ", what}));
}

Diagnostic no_value(string_view element, string_view key) {
    return make(DiagnosticKind::NoValue,
                join({element, " line has no value: write it after the two nodes, or as `", key,
                      "=`"}));
}

Diagnostic bad_value(string_view element) {
    return make(DiagnosticKind::BadValue,
                join({element, " line has text after its two nodes that is not a value, a model "
                               "name or a `key=value` parameter"}));
}

Diagnostic connect_nodes(std::size_t names, bool then_other_word) {
    const string_view other = "word that is not a node name (a `key=value`, a quoted text, …)";
    string found;
    if (!then_other_word) {
        found = node_names(names);
    } else if (names == 0) {
        found = join({"a first ", other});
    } else {
        found = join({node_names(names), " and then a ", other});
    }
    return make(DiagnosticKind::ConnectNodes,
                join({"`.connect` takes two node names (`.connect node1 node2`), but this line "
                      "has ",
                      found}));
}

Diagnostic param_no_value(string_view name) {
    return make(DiagnosticKind::ParamNoValue,
                join({"`.param ", name, "` has no value: the parameter is not defined. HSPICE "
                                        "rejects the deck (a syntax error)"}));
}

Diagnostic func_no_args(string_view name) {
    return make(DiagnosticKind::FuncNoArgs,
                join({"the `.param` function `", name,
                      "` has no arguments: HSPICE P-2019.06 gives a syntax error at the empty `()` "
                      "and rejects the deck (golden `func_zero_args`). Write a `.param` with no "
                      "`()`"}));
}

Diagnostic pwl_odd_values(std::size_t count, string_view last) {
    return make(DiagnosticKind::PwlOddValues,
                join({"the PWL has an odd number of values (", std::to_string(count),
                      "), so its last time point `", last,
                      "` has no value. HSPICE uses a value for it, with a warning (`missing "
                      "terminal voltage`). The values are kept as written"}));
}

Diagnostic pwl_repeat_dropped(string_view repeat, string_view last) {
    return make(DiagnosticKind::PwlRepeatDropped,
                join({"the repeat time `R` of the PWL (", repeat,
                      " s) is not before its last time point `", last,
                      "`, so HSPICE drops the repeat, with a warning (`delay greater than "
                      "piece-wise`). `R` is kept as written"}));
}

Diagnostic stray_cond(string_view keyword) {
    return make(DiagnosticKind::StrayCond, join({"`.", keyword, "` with no open `.if`"}));
}

Diagnostic after_else(string_view keyword) {
    return make(DiagnosticKind::AfterElse,
                join({"`.", keyword, "` after the `.else` of the block"}));
}

Diagnostic missing_endif() { return make(DiagnosticKind::MissingEndif, "`.endif` is missing"); }

Diagnostic duplicate_subckt(string_view name) {
    return make(DiagnosticKind::DuplicateSubckt,
                join({"Duplicate definition of subckt `", name, "`"}));
}

Diagnostic include_chain_too_long(std::size_t limit) {
    return make(DiagnosticKind::IncludeLimit,
                join({"more than ", std::to_string(limit),
                      " files in a chain of includes: this include is skipped"}));
}

Diagnostic includes_too_big() {
    return make(DiagnosticKind::IncludeLimit,
                "the includes expand to too much text (a file that includes others twice?): "
                "this include and all later ones are skipped");
}

Diagnostic circular_include(string_view chain) {
    return make(DiagnosticKind::CircularInclude, join({"Circular definition: ", chain}));
}

} // namespace messages
} // namespace spice
