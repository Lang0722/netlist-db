// The answers as JSON, as they leave the engine (`spice_query`, the bindings).
// An answer is one object with the fields of its struct in answers.h. A page
// is `{"items": [...], "total": n, "next_cursor": "..."}` (`null` on the last
// page). An error is `{"error": {"kind", "message", "suggestions"}}`, plus
// `what` and `name` for a name not found.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

// Writes one JSON value part by part, adding the commas and colons.
class JsonWriter {
  public:
    void begin_object();
    void end_object();
    void begin_array();
    void end_array();
    void key(std::string_view name);
    void string(std::string_view text);
    void number(std::uint64_t value);
    void integer(std::int64_t value);
    // A non-finite number is `null`: JSON has no such number.
    void real(double value);
    void boolean(bool value);
    void null();
    // A field of the open object
    void string(std::string_view name, std::string_view text);
    void number(std::string_view name, std::uint64_t value);
    void real(std::string_view name, double value);
    void boolean(std::string_view name, bool value);

    std::string take() { return std::move(text_); }

  private:
    void before_value();

    std::string text_;
    // A value was written in the open object or array, and no key since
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
std::string to_json(const SignalTraceInfo& answer);
std::string to_json(const NetSummary& answer);
std::string to_json(const LevelInfo& answer);
std::string to_json(const Analyses& answer);
std::string to_json(const Devices& answer);
std::string to_json(const QueryError& error);
std::string to_json(const LoadError& error);
// An error of kind `internal`: an engine bug, described by `what`
std::string internal_error_json(std::string_view what);

} // namespace spice::query
