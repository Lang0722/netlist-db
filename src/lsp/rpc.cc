// The framing of the messages and the envelopes of JSON-RPC.
#include "lsp/rpc.h"

#include <cctype>
#include <charconv>
#include <cstddef>
#include <optional>

namespace spice::lsp {

namespace {

bool same_name(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t k = 0; k < a.size(); ++k) {
        if (std::tolower(static_cast<unsigned char>(a[k])) !=
            std::tolower(static_cast<unsigned char>(b[k]))) {
            return false;
        }
    }
    return true;
}

bool is_space(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }

std::string_view trim_end(std::string_view text) {
    while (!text.empty() && is_space(text.back())) text.remove_suffix(1);
    return text;
}

// The number of the value of a Content-Length header
std::optional<std::size_t> length_of(std::string_view value) {
    while (!value.empty() && is_space(value.front())) value.remove_prefix(1);
    value = trim_end(value);
    if (!value.empty() && value.front() == '+') value.remove_prefix(1);
    std::size_t length = 0;
    const char* end = value.data() + value.size();
    std::from_chars_result read = std::from_chars(value.data(), end, length);
    if (value.empty() || read.ec != std::errc() || read.ptr != end) return std::nullopt;
    return length;
}

} // namespace

Read read_message(std::istream& input, Value& message) {
    std::optional<std::size_t> length;
    std::string line;
    for (;;) {
        if (!std::getline(input, line)) return Read::End;
        std::string_view header = trim_end(line);
        if (header.empty()) break;
        std::size_t colon = header.find(':');
        if (colon != std::string_view::npos &&
            same_name(header.substr(0, colon), "content-length")) {
            length = length_of(header.substr(colon + 1));
        }
    }
    if (!length) return Read::Broken;
    std::string body(*length, '\0');
    input.read(body.data(), static_cast<std::streamsize>(body.size()));
    if (static_cast<std::size_t>(input.gcount()) != body.size()) return Read::Broken;
    parse_json(body, message);
    return Read::Message;
}

void write_message(std::ostream& output, std::string_view body) {
    output << "Content-Length: " << body.size() << "\r\n\r\n";
    output.write(body.data(), static_cast<std::streamsize>(body.size()));
    output.flush();
}

void begin_response(query::JsonWriter& json, const Value& id) {
    json.begin_object();
    json.key("jsonrpc");
    json.string("2.0");
    json.key("id");
    write(json, id);
    json.key("result");
}

void begin_notification(query::JsonWriter& json, std::string_view method) {
    json.begin_object();
    json.key("jsonrpc");
    json.string("2.0");
    json.key("method");
    json.string(method);
    json.key("params");
}

std::string error_response(const Value& id, std::int64_t code, std::string_view message) {
    query::JsonWriter json;
    json.begin_object();
    json.key("jsonrpc");
    json.string("2.0");
    json.key("id");
    write(json, id);
    json.key("error");
    json.begin_object();
    json.key("code");
    json.integer(code);
    json.key("message");
    json.string(message);
    json.end_object();
    json.end_object();
    return json.take();
}

} // namespace spice::lsp
