// The messages of the language server protocol on a byte stream: each one is
// a `Content-Length` header, a blank line, and a JSON-RPC body.
#pragma once

#include <cstdint>
#include <istream>
#include <ostream>
#include <string>
#include <string_view>

#include "query/json_value.h"
#include "query/json.h"

namespace spice::lsp {

using query::Value;

enum class Read {
    Message,
    End,    // the stream ended
    Broken, // a message with no Content-Length, or a body cut short
};

// The next message of `input`. A body that is not JSON is the message `null`,
// which asks for nothing: the stream is still whole after it.
Read read_message(std::istream& input, Value& message);

// Writes the message whose JSON text is `body`.
void write_message(std::ostream& output, std::string_view body);

// Starts the response to the request `id`: its result is the value that is
// written next, and `json.end_object()` ends it.
void begin_response(query::JsonWriter& json, const Value& id);

// Starts the notification `method`: its params are the value that is written
// next, and `json.end_object()` ends it.
void begin_notification(query::JsonWriter& json, std::string_view method);

// The error response to the request `id`
std::string error_response(const Value& id, std::int64_t code, std::string_view message);

} // namespace spice::lsp
