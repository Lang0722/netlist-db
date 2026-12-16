// Why a statement was not read: a reader of a statement fills a Failure and
// returns false, and the parser records it and goes on at the next statement.
#pragma once

#include <utility>

#include "messages.h"
#include "scan/cursor.h"
#include "spice/diagnostic.h"

namespace spice {

struct Failure {
    Diagnostic diagnostic;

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
};

} // namespace spice
