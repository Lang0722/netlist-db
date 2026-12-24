// Why a statement was not read: a reader of a statement fills a Failure and
// returns false, and the parser records it and goes on at the next statement.
#pragma once

#include <utility>

#include "messages.h"
#include "scan/cursor.h"
#include "scan/lines.h"
#include "spice/diagnostic.h"

namespace spice {

struct Failure {
    Diagnostic diagnostic;
    // For TrailingText: where the value that has text after it ends
    std::size_t cut = 0;

    // Each setter returns false: `return failure.syntax(c);`.

    // A syntax error at `at`.
    bool syntax(const Cursor& at) {
        diagnostic = messages::syntax();
        diagnostic.at = span_at(at, 0);
        return false;
    }

    // An error about the whole statement.
    bool set(Diagnostic d) {
        diagnostic = std::move(d);
        return false;
    }

    bool at_word(Diagnostic d, Span word) {
        diagnostic = std::move(d);
        diagnostic.at = word;
        return false;
    }

    // An error whose reading stopped at `at`.
    bool at_place(Diagnostic d, const Cursor& at) {
        diagnostic = std::move(d);
        diagnostic.at = span_at(at, 0);
        return false;
    }

    // Text at `at`, after a value that ends at byte `value_end`
    bool trailing_text(std::size_t value_end, Span at) {
        cut = value_end;
        return at_word(messages::trailing_text(), at);
    }
};

// Moves `c` to the next statement, or fails with TrailingText
inline bool end_statement(Cursor& c, Failure& failure) {
    Cursor next;
    if (!statement_ends(c, next)) return failure.trailing_text(c.offset, span_at(next, 0));
    c = next;
    return true;
}

} // namespace spice
