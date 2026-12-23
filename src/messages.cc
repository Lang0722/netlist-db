#include "messages.h"

#include <initializer_list>

namespace spice {

Severity Diagnostic::severity() const {
    switch (kind) {
    case DiagnosticKind::Io:
    case DiagnosticKind::NoLibSection:
    case DiagnosticKind::Unsupported:
    case DiagnosticKind::Semicolon:
    case DiagnosticKind::ControlBlock:
    case DiagnosticKind::IncludeLimit:
    case DiagnosticKind::CircularInclude:
    case DiagnosticKind::LineInQuotes:
    case DiagnosticKind::CommentInParens:
    case DiagnosticKind::DollarInQuotes:
    case DiagnosticKind::Braces:
    case DiagnosticKind::ReservedName:
    case DiagnosticKind::FuncNoArgs:
    case DiagnosticKind::DataRows:
    case DiagnosticKind::DuplicatePort:
    case DiagnosticKind::DuplicateSubckt:
    case DiagnosticKind::DuplicateModel:
    case DiagnosticKind::DuplicateData:
        return Severity::Error;
    case DiagnosticKind::Unknown:
    case DiagnosticKind::NonHspice:
    case DiagnosticKind::Encrypted:
    case DiagnosticKind::UnreadBlock:
    case DiagnosticKind::UnreadOutput:
    case DiagnosticKind::WordAlone:
    case DiagnosticKind::Encoding:
    case DiagnosticKind::LoneCr:
    case DiagnosticKind::BracesOutput:
    case DiagnosticKind::ParamNoValue:
    case DiagnosticKind::PwlOddValues:
    case DiagnosticKind::PwlRepeatDropped:
    case DiagnosticKind::TempInSubckt:
        return Severity::Warning;
    default:
        return Severity::SyntaxError;
    }
}

const char* kind_name(DiagnosticKind kind) {
    switch (kind) {
    case DiagnosticKind::Io: return "file_unreadable";
    case DiagnosticKind::NoLibSection: return "lib_section_missing";
    case DiagnosticKind::Syntax:
    case DiagnosticKind::OrphanContinuation: return "syntax_error";
    case DiagnosticKind::Unknown: return "unknown_command";
    case DiagnosticKind::Unsupported: return "unsupported_form";
    case DiagnosticKind::NonHspice: return "not_hspice";
    case DiagnosticKind::Encrypted: return "encrypted_block";
    case DiagnosticKind::UnreadBlock: return "unread_block";
    case DiagnosticKind::ControlBlock: return "control_block";
    case DiagnosticKind::UnreadAnalysis: return "unread_analysis";
    case DiagnosticKind::UnreadOutput: return "unread_output";
    case DiagnosticKind::UnreadMeasure: return "unread_measure";
    case DiagnosticKind::WordAlone: return "word_alone";
    case DiagnosticKind::Encoding: return "non_utf8";
    case DiagnosticKind::LoneCr: return "lone_cr";
    case DiagnosticKind::Semicolon: return "semicolon_comment";
    case DiagnosticKind::StrayEnds: return "stray_ends";
    case DiagnosticKind::MissingEnds: return "missing_ends";
    case DiagnosticKind::TrailingText: return "trailing_text";
    case DiagnosticKind::AlterInSubckt: return "alter_in_subckt";
    case DiagnosticKind::MissingUnprot: return "missing_unprot";
    case DiagnosticKind::NestingTooDeep: return "nesting_too_deep";
    case DiagnosticKind::PlusAfterTitle: return "plus_after_title";
    case DiagnosticKind::LineInQuotes: return "quoted_comment_line";
    case DiagnosticKind::CommentInParens: return "paren_comment_line";
    case DiagnosticKind::DollarInQuotes: return "quoted_dollar";
    case DiagnosticKind::Braces: return "braces";
    case DiagnosticKind::BracesOutput: return "braces_output";
    case DiagnosticKind::NodeCount: return "node_count";
    case DiagnosticKind::NoModel: return "no_model";
    case DiagnosticKind::NoSubcktName: return "no_subckt_name";
    case DiagnosticKind::MissingKey: return "missing_key";
    case DiagnosticKind::UnknownElement: return "unknown_element";
    case DiagnosticKind::TooManyValues: return "too_many_values";
    case DiagnosticKind::DigitFirstModel: return "digit_first_model";
    case DiagnosticKind::BadSource: return "bad_source";
    case DiagnosticKind::BadInductors: return "bad_inductors";
    case DiagnosticKind::NoValue: return "no_value";
    case DiagnosticKind::BadValue: return "bad_value";
    case DiagnosticKind::ConnectNodes: return "connect_form";
    case DiagnosticKind::ParamNoValue: return "param_no_value";
    case DiagnosticKind::ReservedName: return "reserved_name";
    case DiagnosticKind::FuncNoArgs: return "func_no_args";
    case DiagnosticKind::DataRows: return "data_rows";
    case DiagnosticKind::PwlOddValues: return "pwl_odd_values";
    case DiagnosticKind::PwlRepeatDropped: return "pwl_repeat_dropped";
    case DiagnosticKind::AnalysisInSubckt: return "analysis_in_subckt";
    case DiagnosticKind::TempInSubckt: return "temp_in_subckt";
    case DiagnosticKind::StrayCond: return "stray_cond";
    case DiagnosticKind::AfterElse: return "after_else";
    case DiagnosticKind::MissingEndif: return "missing_endif";
    case DiagnosticKind::DuplicatePort: return "duplicate_port";
    case DiagnosticKind::DuplicateSubckt: return "duplicate_subckt";
    case DiagnosticKind::DuplicateModel: return "duplicate_model";
    case DiagnosticKind::DuplicateData: return "duplicate_data";
    case DiagnosticKind::IncludeLimit: return "include_limit";
    case DiagnosticKind::CircularInclude: return "include_cycle";
    }
    return "";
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

constexpr string_view kNumberNote =
    " (a number in this place has no letters after its scale: `2u`, not `2umos`)";

// `no node name`, `one node name`, `3 node names`
string node_names(std::size_t n) {
    if (n == 0) return "no node name";
    if (n == 1) return "one node name";
    return std::to_string(n) + " node names";
}

} // namespace

Diagnostic io(string_view path, string_view reason) {
    return make(DiagnosticKind::Io, join({"Cannot read \"", path, "\": ", reason}));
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
                join({"a `.prot freelib` block of ", std::to_string(lines),
                      lines == 1 ? " line" : " lines",
                      " is encrypted: its text is not read, and what it defines is missing"}));
}

Diagnostic encoding() {
    return make(DiagnosticKind::Encoding,
                "The file is not valid UTF-8: each byte that is not UTF-8 was read as a private "
                "character (the first one is on this line)");
}

Diagnostic lone_cr() {
    return make(DiagnosticKind::LoneCr,
                "Lone CR line ends were read as line ends (the first one ends this line). HSPICE "
                "on Windows reads a lone CR as a space: to it these lines are one line, and a "
                "file with only CR line ends is one title line");
}

// `pf_semicolon`, `pf2_semicolon_tail`
Diagnostic semicolon() {
    return make(DiagnosticKind::Semicolon,
                "`;` comments, as ngspice and PSpice have them, were read as comments (the first "
                "one is on this line). HSPICE P-2019.06 reads the words after a `;` as more "
                "values, and rejects a line that starts with `;`: it needs a `$`");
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
    return make(DiagnosticKind::MissingUnprot, "`.prot freelib` has no `.unprot`");
}

Diagnostic unread_block(string_view command, std::size_t lines, bool is_ignored) {
    if (command == "control" && !is_ignored) {
        return make(DiagnosticKind::ControlBlock,
                    join({"a `.control` block of ngspice commands (", std::to_string(lines),
                          " lines): HSPICE has no such block. It ignores `.control`, `.endc` and "
                          "each line with one word, with a warning, and reads the other lines as "
                          "elements. The block is kept as text, and its lines are no elements "
                          "here"}));
    }
    return make(DiagnosticKind::UnreadBlock,
                join({"`.", command, "` block of ", std::to_string(lines),
                      " lines is not read: its statements are skipped"}));
}

Diagnostic unread_analysis(string_view command) {
    string_view form = "op [format] [time ...]";
    if (command == "tran") {
        form = "tran step stop [step stop ...] [start=time] [uic] [sweep ...]";
    } else if (command == "dc") {
        form = "dc name start stop step [name start stop step] or [sweep ...]";
    } else if (command == "ac") {
        form = "ac dec|oct|lin np start stop [sweep ...]";
    } else if (command == "temp") {
        form = "temp t1 [t2 ...]";
    }
    return make(DiagnosticKind::UnreadAnalysis,
                join({"the `.", command, "` line does not read here: its form is `.", form,
                      "`. HSPICE stops at it"}));
}

Diagnostic unread_output(string_view command) {
    return make(DiagnosticKind::UnreadOutput,
                join({"the `.", command, "` line does not read here: HSPICE ignores the whole "
                      "line, with a warning. An expression is `par('v(a)+v(b)')`"}));
}

Diagnostic ignored_outputs(string_view command, string_view word) {
    return make(DiagnosticKind::UnreadOutput,
                join({"`", word, "` is no output of a `.", command, "` line: HSPICE ignores it "
                      "and all that follows on the line, with a warning"}));
}

Diagnostic output_without_name(string_view function) {
    return make(DiagnosticKind::UnreadOutput,
                join({"`", function, "` needs a name in parentheses, as `v(a)` and `i(r1)`: "
                      "HSPICE ignores this output, with a warning"}));
}

Diagnostic unread_measure(string_view word) {
    return make(DiagnosticKind::UnreadMeasure,
                join({"HSPICE stops at this `.meas` line, which ",
                      word.empty() ? "is not complete" : join({"does not read at `", word, "`"}),
                      ". After the name comes `trig v(a) val=1 rise=1 targ "
                      "v(b) val=1 fall=1`, `find v(a) at=1n`, `[find v(a)] when v(b)=1`, `deriv "
                      "v(a) at=1n`, `avg|integ|max|min|pp|rms v(a) [from=1n] [to=2n]`, `err1 v(a) "
                      "v(b)` or `param='expression'`"}));
}

Diagnostic unread_block_no_end(string_view command, string_view closing) {
    return make(DiagnosticKind::Unsupported,
                join({"`.", command, "` has no `.", closing,
                      "`: it is not read, and the rest of the file is skipped"}));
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

// `brace_print`, `brace_probe`, `param_braces`, `brace_quoted_param`, `rcl_quoted_dollar`,
// `paren_cmtline_call`, `quoted_cmtline`, `quoted_blank_line`
Diagnostic value_fault(Value::Fault fault, bool output) {
    switch (fault) {
    case Value::Fault::Braces:
        if (output) {
            return make(DiagnosticKind::BracesOutput,
                        "HSPICE P-2019.06 reads `{` and `}` as `[` and `]`: it ignores this "
                        "output (a syntax error, or a node such as `[a]` that it does not find), "
                        "with a warning, and runs the deck");
        }
        return make(DiagnosticKind::Braces,
                    "`{...}` is not an expression in HSPICE P-2019.06: it reads `{` and `}` as "
                    "`[` and `]`, also inside quotes, and rejects the deck. Write the expression "
                    "in quotes without braces, `'...'`. The value has no number");
    case Value::Fault::DollarInQuotes:
        return make(DiagnosticKind::DollarInQuotes,
                    "a `$` inside quotes: HSPICE P-2019.06 does not read it as the start of a "
                    "comment there, and it rejects the deck. The value has no number");
    case Value::Fault::CommentInParens:
        return make(DiagnosticKind::CommentInParens,
                    "a `*` comment line inside open parentheses with no quotes: HSPICE P-2019.06 "
                    "reads it as a part of the expression, and it rejects the deck. The value "
                    "has no number");
    default:
        return make(DiagnosticKind::LineInQuotes,
                    "a line inside quotes that is not a `+` line (a comment line or a blank "
                    "line): HSPICE P-2019.06 rejects the deck. The value has no number");
    }
}

Diagnostic node_count(string_view element, string_view want, std::size_t found) {
    return make(DiagnosticKind::NodeCount,
                join({element, " needs ", want, " nodes, but this line has ",
                      std::to_string(found)}));
}

Diagnostic no_model(string_view element) {
    return make(DiagnosticKind::NoModel, join({element, " line has no model name"}));
}

Diagnostic no_subckt_name() {
    return make(DiagnosticKind::NoSubcktName, "an `X` line has no subcircuit name");
}

Diagnostic missing_key(string_view element, string_view key) {
    return make(DiagnosticKind::MissingKey, join({element, " needs `", key, "`"}));
}

Diagnostic unknown_element(string_view name) {
    return make(DiagnosticKind::UnknownElement,
                join({"`", name, "`: HSPICE has no element with this first letter"}));
}

Diagnostic too_many_values(string_view element, std::size_t found, Names names,
                           string_view after) {
    return make(DiagnosticKind::TooManyValues,
                join({element, " line has ", std::to_string(found), " numbers after ", after,
                      ", but at most ", std::to_string(names.count), " ",
                      names.count == 1 ? "is" : "are", " read (", names.text, ")"}));
}

Diagnostic digit_first_model(string_view element, string_view name, bool or_number) {
    return make(DiagnosticKind::DigitFirstModel,
                join({element, " line has `", name,
                      "` in the place of its model name: HSPICE rejects a model name that starts "
                      "with a digit",
                      or_number ? kNumberNote : ""}));
}

Diagnostic bad_source(string_view element, string_view what) {
    return make(DiagnosticKind::BadSource, join({element, " line: ", what}));
}

Diagnostic bad_inductors(string_view element, string_view what) {
    return make(DiagnosticKind::BadInductors, join({element, " line: ", what}));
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

Diagnostic data_rows(string_view name, std::size_t values, std::size_t params) {
    const std::string found = values == 0 ? "no rows"
                                          : join({std::to_string(values), " values for ",
                                                  std::to_string(params), " parameters"});
    return make(DiagnosticKind::DataRows,
                join({"the `.data` block `", name, "` has ", found, ": HSPICE rejects the deck"}));
}

Diagnostic data_value(string_view name) {
    return make(DiagnosticKind::Syntax,
                join({"a word in the rows of the `.data` block `", name,
                      "` is not a number: HSPICE rejects the deck. The rows go up to the next "
                      "command, such as `.enddata`. With the word `dataform` after the names, a "
                      "value can be a parameter or an expression"}));
}

Diagnostic word_alone(string_view word) {
    return make(DiagnosticKind::WordAlone,
                join({"`", word, "` is alone on its line, with no nodes and no value: HSPICE "
                                 "ignores the line, with a warning"}));
}

Diagnostic reserved_name(string_view name) {
    return make(DiagnosticKind::ReservedName,
                join({"a parameter or a function cannot have the name `", name,
                      "`: HSPICE keeps it for a variable of the simulation, and rejects the "
                      "deck"}));
}

// `func_zero_args`
Diagnostic func_no_args(string_view name) {
    return make(DiagnosticKind::FuncNoArgs,
                join({"the `.param` function `", name,
                      "` has no arguments: HSPICE P-2019.06 gives a syntax error at the empty `()` "
                      "and rejects the deck. Write a `.param` with no `()`"}));
}

Diagnostic pwl_odd_values(std::size_t count, string_view last, bool value_first) {
    const string_view word = value_first ? "value" : "time point";
    const string_view missing = value_first ? "time" : "value";
    return make(DiagnosticKind::PwlOddValues,
                join({"the PWL has an odd number of values (", std::to_string(count),
                      "), so its last ", word, " `", last, "` has no ", missing, ". HSPICE uses a ",
                      missing, " for it, with a warning (`missing terminal ",
                      value_first ? "time" : "voltage", "`). The values are kept as written"}));
}

Diagnostic pwl_repeat_dropped(string_view repeat, string_view last) {
    return make(DiagnosticKind::PwlRepeatDropped,
                join({"the repeat time `R` of the PWL (", repeat,
                      " s) is not before its last time point `", last,
                      "`, so HSPICE drops the repeat, with a warning (`delay greater than "
                      "piece-wise`). `R` is kept as written"}));
}

Diagnostic analysis_in_subckt(string_view command) {
    const bool temp = command == "temp";
    return make(temp ? DiagnosticKind::TempInSubckt : DiagnosticKind::AnalysisInSubckt,
                join({"a `.", command, "` line in a `.subckt`: HSPICE ",
                      temp ? "ignores it, with a warning" : "stops at it"}));
}

Diagnostic stray_cond(string_view keyword) {
    return make(DiagnosticKind::StrayCond, join({"`.", keyword, "` with no open `.if`"}));
}

Diagnostic after_else(string_view keyword) {
    return make(DiagnosticKind::AfterElse,
                join({"`.", keyword, "` after the `.else` of the block"}));
}

Diagnostic missing_endif() { return make(DiagnosticKind::MissingEndif, "`.endif` is missing"); }

Diagnostic duplicate_port(string_view port, string_view subckt) {
    return make(DiagnosticKind::DuplicatePort,
                join({"port `", port, "` of subckt `", subckt,
                      "` is written twice: HSPICE rejects the definition"}));
}

Diagnostic duplicate_definition(DiagnosticKind kind, string_view name, std::uint32_t line,
                                string_view file) {
    const string_view what = kind == DiagnosticKind::DuplicateModel  ? "model"
                             : kind == DiagnosticKind::DuplicateData ? "`.data` block"
                                                                     : "subckt";
    std::string message = join({"Duplicate definition of ", what, " `", name, "`: "});
    if (line == 0) {
        message += "its file is read twice";
    } else {
        message += join({"the first is at line ", std::to_string(line),
                         file.empty() ? "" : " of ", file});
    }
    return make(kind, std::move(message));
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
