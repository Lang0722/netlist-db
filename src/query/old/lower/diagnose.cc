// The parser's diagnostics in the words of the queries (a code, then what is
// wrong and what the loader did), and the quote forms that HSPICE rejects.
#include "query/old/lower/lowering.h"
#include "text/chars.h"

namespace spice::query::old {

namespace {

using std::string;
using std::string_view;

const char* const kSkipped = "The statement was skipped";

const char* const kBraces =
    "`{...}` is not an expression in HSPICE P-2019.06: it reads `{` and `}` as `[` and `]`, "
    "also inside quotes, and rejects this deck. Write the expression in quotes without braces, "
    "`'...'`. The statement was skipped, so it gives no value";

const char* const kStep =
    "unknown command `.step`: HSPICE P-2019.06 ignores it with a warning (`unknown command "
    "\".step\" is ignored`) and sweeps nothing. It was ignored";

// The kinds where a `{` can be what made the parser fail
bool can_be_braces(DiagnosticKind kind) {
    switch (kind) {
    case DiagnosticKind::Syntax:
    case DiagnosticKind::TrailingText:
    case DiagnosticKind::NoValue:
    case DiagnosticKind::BadValue:
    // `V1 a 0 DC {x}`: "`DC` has no value after it"
    case DiagnosticKind::BadSource:
    // `D1 a b dmod area={x}`: the `area=` that fails reads as a node
    case DiagnosticKind::NodeCount:
    case DiagnosticKind::NoModel:
    case DiagnosticKind::NoSubcktName:
    case DiagnosticKind::TooManyValues:
    case DiagnosticKind::ValueThenModel:
    case DiagnosticKind::BadPositional:
    case DiagnosticKind::DigitFirstModel:
    case DiagnosticKind::NotModelName:
    case DiagnosticKind::NotModelNameDigit:
        return true;
    default:
        return false;
    }
}

struct Described {
    const char* code;
    string what;
};

Described with(const char* code, const string& message, const char* then) {
    return Described{code, message + ". " + then};
}

// For a diagnostic with no text of its own here. `line`: the statement's
// line, as shown.
Described describe(const Diagnostic& d, string_view text, string_view line) {
    const string& message = d.message;
    switch (d.kind) {
    case DiagnosticKind::Syntax:
    case DiagnosticKind::OrphanContinuation:
        return {"syntax_error", string("syntax error. ") + kSkipped};
    case DiagnosticKind::Unsupported: return {"unsupported_form", message};
    case DiagnosticKind::NonHspice: return {"not_hspice", message};
    case DiagnosticKind::Encrypted: return {"encrypted_block", message};
    case DiagnosticKind::TitleIsElement: return {"title_is_element", message};
    case DiagnosticKind::Unknown:
        return {"unknown_command", "unknown command `." +
                                       string(text_of(text, d.at)) +
                                       "`. It was ignored"};
    case DiagnosticKind::StrayEnds: return with("stray_ends", message, "It was ignored");
    case DiagnosticKind::MissingEnds:
        return with("missing_ends", message, "The definition takes the rest of the file");
    case DiagnosticKind::TrailingText: {
        bool ends = starts_with_ignore_case(line, ".ends") || starts_with_ignore_case(line, ".eom");
        return with("trailing_text", message,
                    ends ? "The text was ignored, and the line still ends its definition"
                         : kSkipped);
    }
    case DiagnosticKind::AlterInSubckt: return with("alter_in_subckt", message, kSkipped);
    case DiagnosticKind::MissingUnprot:
        return with("missing_unprot", message,
                    "The rest of the file is protected and was not parsed");
    case DiagnosticKind::NestingTooDeep: return {"nesting_too_deep", message};
    case DiagnosticKind::PlusAfterTitle:
        return with("plus_after_title", message, "Its lines were skipped");
    case DiagnosticKind::NodeCount: return with("node_count", message, kSkipped);
    case DiagnosticKind::NoModel: return with("no_model", message, kSkipped);
    case DiagnosticKind::NoSubcktName: return with("no_subckt_name", message, kSkipped);
    case DiagnosticKind::TooManyValues: return with("too_many_values", message, kSkipped);
    case DiagnosticKind::ValueThenModel: return with("value_then_model", message, kSkipped);
    case DiagnosticKind::BadPositional: return with("bad_positional", message, kSkipped);
    case DiagnosticKind::DigitFirstModel:
    case DiagnosticKind::NotModelNameDigit:
        return with("digit_first_model", message, kSkipped);
    case DiagnosticKind::NotModelName: return with("bad_model_name", message, kSkipped);
    case DiagnosticKind::BadSource: return with("bad_source", message, kSkipped);
    case DiagnosticKind::NoValue: return with("no_value", message, kSkipped);
    case DiagnosticKind::BadValue: return with("bad_value", message, kSkipped);
    case DiagnosticKind::ConnectNodes: return with("connect_form", message, kSkipped);
    case DiagnosticKind::ParamNoValue:
        return with("param_no_value", message, "Only this item was skipped");
    // Include lines (`include_error`), kinds with their own warning
    // (`parser_diagnostic`), and netlist-build kinds the parser does not give
    default:
        return {"parser_failed", message};
    }
}

} // namespace

void Lowering::parser_diagnostic(const Diagnostic& d, const Place& at) {
    switch (d.kind) {
    // reported by `non_utf8`, `quote_check`, `pwl_warnings` and the lowering
    // of functions
    case DiagnosticKind::Encoding:
    case DiagnosticKind::LineInQuotes:
    case DiagnosticKind::FuncNoArgs:
    case DiagnosticKind::PwlOddValues:
    case DiagnosticKind::PwlRepeatDropped:
        return;
    case DiagnosticKind::LoneCr: {
        // once per file, also when read for two `.lib` sections
        const string& path = db_.files[at.file].path;
        if (warned_lone_cr_.insert(path).second) {
            report(Level::Warning, "lone_cr", "\"" + path + "\": " + d.message,
                   loc(at, deck_.files[at.file]->lone_cr_line));
        }
        return;
    }
    default: break;
    }
    string_view file_text = text(at);
    if (d.pos.is_set() && can_be_braces(d.kind) && has_braces(file_text, d.pos.start)) {
        return report_statement(Level::Error, "braces", kBraces, d.pos, at);
    }
    if (d.kind == DiagnosticKind::Unknown &&
        equals_ignore_case(text_of(file_text, d.at), "step")) {
        return report_statement(Level::Warning, "unknown_command", kStep, d.pos, at);
    }
    string_view line;
    if (d.pos.is_set()) line = error_line_.line_at(at.file, file_text, d.pos.start);
    Described described = describe(d, file_text, line);
    const bool item_skipped = d.kind == DiagnosticKind::ParamNoValue;
    Level level = item_skipped ? Level::Warning : Level::Error;
    if (d.kind == DiagnosticKind::MissingEnds && d.pos.is_set()) {
        db_.missing_ends.push_back(loc(at, d.pos.line));
    }
    report_statement(level, described.code, std::move(described.what), d.pos, at);
}

// An include line whose file was not read
void Lowering::include_error(const IncludeResult& result, const Place& at) {
    const Diagnostic& d = result.error;
    if (d.kind == DiagnosticKind::NoLibSection) {
        report_statement(Level::Error, "lib_section_missing",
                         "section `" + result.section + "` is not in \"" + result.path +
                             "\". This `.lib` call loads nothing",
                         d.pos, at);
    } else {
        report_statement(Level::Error, "file_unreadable",
                         "cannot read the included file: " + d.message +
                             ". Its statements are missing",
                         d.pos, at);
    }
}

// Appends the statement's line to `what` when `pos` is set
void Lowering::report_statement(Level level, const char* code, std::string what, Pos pos,
                                const Place& at) {
    if (!pos.is_set()) return report(level, code, std::move(what));
    what += ". Line: `";
    what += error_line_.line_at(at.file, text(at), pos.start);
    what += "`";
    report(level, code, std::move(what), loc(at, pos.line));
}

// HSPICE rejects a value with a non-`+` line inside quotes, a `*` comment
// line inside open parentheses, or a `$` inside quotes. Such a value then
// resolves to nothing.
void Lowering::quote_check(TextRef ref, LocIdx loc) {
    string_view file_text = db_.files[ref.file].text;
    string_view raw = file_text.substr(ref.start, ref.end - ref.start);
    if (raw.find_first_of("\n$") == string_view::npos) return;
    bool quoted = ref.start > 0 && file_text[ref.start - 1] == '\'';
    const char* code = "";
    const char* what = "";
    switch (raw_quote_fault(raw, quoted)) {
    case QuoteFault::None: return;
    case QuoteFault::CommentLine:
        code = "quoted_comment_line";
        what = "a line inside quotes that is not a `+` line (a `*` or `$` comment line, a blank "
               "line, or a line with only spaces): HSPICE P-2019.06 does not go on with the "
               "quoted text on the `+` line after it, and it rejects this deck (golden "
               "`quoted_cmtline`, `quoted_dollarline_elem`, `quoted_blank_line`, "
               "`quoted_spaces_elem`: \"string misses dexter quotation mark\"). A `+` line with "
               "no text inside quotes is passed over (golden `quoted_plus_empty_elem`), and "
               "outside quotes a `+` line after a comment line or a blank line goes on with the "
               "statement (golden `plus_after_cmtline`, `plus_after_blank`)";
        break;
    case QuoteFault::ParenCommentLine:
        code = "paren_comment_line";
        what = "a `*` comment line inside open parentheses with no quotes: HSPICE P-2019.06 "
               "reads the comment line as a part of the expression, and it rejects this deck "
               "(golden `paren_cmtline_call`: \"Illegal character in statement\"). A blank line "
               "there is passed over (golden `paren_blank_call`)";
        break;
    case QuoteFault::Dollar:
        code = "quoted_dollar";
        what = "a `$` inside quotes: HSPICE P-2019.06 does not read it as the start of a "
               "comment there, and it rejects this deck (golden `rcl_quoted_dollar`: "
               "\"Undefined parameter or function definition\"; `rcl_quoted_dollar_line`: "
               "\"Illegal character in statement\")";
        break;
    }
    report(Level::Error, code,
           string(what) + ". Answers give no value for this text. Line: `" +
               line_at(file_text, ref.start) + "`",
           loc);
}

} // namespace spice::query::old
