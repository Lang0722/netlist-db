// The faults that HSPICE rejects inside the text of a value. Rules measured
// on HSPICE: golden/NOTES.md, "Comments, quotes and continuation lines".
#include "parse/value_faults.h"

#include <algorithm>

#include "scan/lines.h"
#include "text/chars.h"

namespace spice {

using std::string_view;
using Fault = Value::Fault;

Value::Fault value_fault(string_view text, bool quoted) {
    auto can_fault = [](char c) { return c == '\n' || c == '$' || c == '{' || c == '}'; };
    if (std::none_of(text.begin(), text.end(), can_fault)) return Fault::None;
    bool braces = false;
    bool dollar = false;
    // The quote that is open, or 0. A quoted text is inside its quotes to
    // its end.
    char quote = quoted ? '\'' : '\0';
    std::size_t depth = 0; // the open parentheses outside quotes
    for (bool first = true; !text.empty(); first = false) {
        string_view line = take_line(text);
        if (!first && !starts_with(trim_start(line), '+')) {
            // A line inside quotes that is not a `+` line (golden
            // `quoted_cmtline`, `quoted_blank_line`), and a `*` comment line
            // inside open parentheses (golden `paren_cmtline_call`). Else a
            // comment or blank line is passed over.
            if (quote != '\0') return Fault::LineInQuotes;
            if (depth > 0 && starts_with(trim_start(line), '*')) return Fault::CommentInParens;
            continue;
        }
        for (char c : line) {
            braces = braces || c == '{' || c == '}';
            if (quote != '\0') {
                dollar = dollar || c == '$';
                if (c == quote && !quoted) quote = '\0';
            } else if (c == '\'' || c == '"') {
                quote = c;
            } else if (c == '(') {
                ++depth;
            } else if (c == ')') {
                if (depth > 0) --depth;
            } else if (c == '$') {
                break; // a comment
            }
        }
    }
    if (braces) return Fault::Braces;
    return dollar ? Fault::DollarInQuotes : Fault::None;
}

void mark_cut_value(Scope& scope, Record record, std::size_t stop) {
    for_each_value(scope, record, [&](Value& value) {
        if (!value.is_set() || value.written().end() != stop) return;
        // (only an expression has a fault)
        value = Value::expr(value.text(), value.quoted());
        value.set_fault(Fault::TextAfter);
    });
}

} // namespace spice
