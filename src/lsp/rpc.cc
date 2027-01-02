// The framing of the messages.
#include "lsp/rpc.h"

#include <charconv>
#include <cstddef>
#include <optional>

#include "text/chars.h"

namespace spice::lsp {

namespace {

// The number of the value of a Content-Length header
std::optional<std::size_t> length_of(std::string_view value) {
    value = trim(value);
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
            equals_ignore_case(header.substr(0, colon), "content-length")) {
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

} // namespace spice::lsp
