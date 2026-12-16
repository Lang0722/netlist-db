// Why a statement was not read.
//
// A reader of a statement returns false and fills a Failure. The loop over
// the statements (file_parser.cc) records it as a diagnostic at the start
// of the statement, and goes on at the next statement.
#pragma once

#include <utility>

#include "messages.h"
#include "scan/cursor.h"
#include "spice/diagnostic.h"

namespace spice {

struct Failure {
    Diagnostic diagnostic;

    // Each function sets the failure and returns false, so that a reader
    // can write `return failure.syntax(c);`.

    // The text at `at` does not read: a syntax error.
    bool syntax(const Cursor& at) {
        diagnostic = messages::syntax();
        diagnostic.at = span_at(at, 0);
        return false;
    }

    // `d`, an error about the whole statement.
    bool set(Diagnostic d) {
        diagnostic = std::move(d);
        return false;
    }

    // `d`, an error about the word `word`.
    bool at_word(Diagnostic d, Span word) {
        diagnostic = std::move(d);
        diagnostic.at = word;
        return false;
    }

    // `d`, an error whose reading stopped at `at`.
    bool at_place(Diagnostic d, const Cursor& at) {
        diagnostic = std::move(d);
        diagnostic.at = span_at(at, 0);
        return false;
    }
};

} // namespace spice
