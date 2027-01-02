// The envelopes of JSON-RPC 2.0: the language server and the MCP server answer in them.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "query/json.h"
#include "query/json_value.h"

namespace spice::query {

// Starts the response to the request `id`: its result is the value that is written next, and
// `json.end_object()` ends it
void begin_response(JsonWriter& json, const Value& id);

// Starts the notification `method`: its params are the value that is written next, and
// `json.end_object()` ends it
void begin_notification(JsonWriter& json, std::string_view method);

// The error response to the request `id`
std::string error_response(const Value& id, std::int64_t code, std::string_view message);

// The codes that JSON-RPC itself has
constexpr std::int64_t kParseError = -32700;
constexpr std::int64_t kInvalidRequest = -32600;
constexpr std::int64_t kMethodNotFound = -32601;
constexpr std::int64_t kInvalidParams = -32602;
constexpr std::int64_t kInternalError = -32603;

} // namespace spice::query
