// The messages of the language server protocol on a byte stream: each one is
// a `Content-Length` header, a blank line, and a JSON-RPC body.
#pragma once

#include <istream>
#include <ostream>
#include <string>
#include <string_view>

#include "query/json_rpc.h"
#include "query/json_value.h"

namespace spice::lsp {

using query::begin_notification;
using query::begin_response;
using query::error_response;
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

} // namespace spice::lsp
