// The answers as JSON: the form in which they leave the engine (the tool
// `spice_query`, and the bindings).
//
// An answer is one JSON object with the fields of its struct in
// answers.h, under the same names. A list in pages is `{"items": [...],
// "total": n, "next_cursor": "..."}`, with `null` for the cursor of the
// last page. An error is `{"error": {"kind": ..., "message": ...,
// "suggestions": [...]}}`; the error of a name that was not found also
// has `what` (what was looked for) and `name` (the name asked).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "query/answers.h"
#include "query/load.h"

namespace spice::query {

// Writes one JSON value, part by part. The commas and colons are added
// here: a caller names the parts in their order.
class JsonWriter {
  public:
    void begin_object();
    void end_object();
    void begin_array();
    void end_array();
    // The key of the next value of the open object
    void key(std::string_view name);
    void string(std::string_view text);
    void number(std::uint64_t value);
    // A number that is not whole. One that is not finite is `null`: JSON
    // has no such number.
    void real(double value);
    void boolean(bool value);
    void null();

    // The text written so far
    std::string take() { return std::move(text_); }

  private:
    void before_value();

    std::string text_;
    // Whether the next value needs a comma before it: a value was written
    // in the open object or array, and no key since
    bool needs_comma_ = false;
};

std::string to_json(const Paged<SubcktRow>& answer);
std::string to_json(const Paged<InstanceRef>& answer);
std::string to_json(const Paged<DiagnosticRow>& answer);
std::string to_json(const Summary& answer);
std::string to_json(const SubcktInfo& answer);
std::string to_json(const SubcktText& answer);
std::string to_json(const ElementInfo& answer);
std::string to_json(const Resolved& answer);
std::string to_json(const ElementParams& answer);
std::string to_json(const ModelParams& answer);
std::string to_json(const NetInfo& answer);
std::string to_json(const NetTrace& answer);
std::string to_json(const QueryError& error);
std::string to_json(const LoadError& error);
// The error of the kind `internal`: a bug of the engine, which `what`
// describes
std::string internal_error_json(std::string_view what);

} // namespace spice::query
