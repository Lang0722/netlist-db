#include "query/json.h"

namespace spice::query {

// ------------------------------------------------------------ the writer

void JsonWriter::before_value() {
    if (needs_comma_) text_ += ',';
    needs_comma_ = true;
}

void JsonWriter::begin_object() {
    before_value();
    text_ += '{';
    needs_comma_ = false;
}

void JsonWriter::end_object() {
    text_ += '}';
    needs_comma_ = true;
}

void JsonWriter::begin_array() {
    before_value();
    text_ += '[';
    needs_comma_ = false;
}

void JsonWriter::end_array() {
    text_ += ']';
    needs_comma_ = true;
}

void JsonWriter::key(std::string_view name) {
    string(name);
    text_ += ':';
    needs_comma_ = false;
}

void JsonWriter::string(std::string_view text) {
    static constexpr char kHex[] = "0123456789abcdef";
    before_value();
    text_ += '"';
    for (char c : text) {
        switch (c) {
        case '"': text_ += "\\\""; break;
        case '\\': text_ += "\\\\"; break;
        case '\n': text_ += "\\n"; break;
        case '\r': text_ += "\\r"; break;
        case '\t': text_ += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                text_ += "\\u00";
                text_ += kHex[(c >> 4) & 0xf];
                text_ += kHex[c & 0xf];
            } else {
                text_ += c;
            }
        }
    }
    text_ += '"';
}

void JsonWriter::number(std::uint64_t value) {
    before_value();
    text_ += std::to_string(value);
}

void JsonWriter::boolean(bool value) {
    before_value();
    text_ += value ? "true" : "false";
}

void JsonWriter::null() {
    before_value();
    text_ += "null";
}

// ----------------------------------------------------------- the answers

namespace {

void write(JsonWriter& out, const std::string& text) { out.string(text); }

void write(JsonWriter& out, const Loc& loc) {
    out.begin_object();
    out.key("file");
    out.string(loc.file);
    out.key("line");
    out.number(loc.line);
    out.end_object();
}

template <class T>
void write(JsonWriter& out, const std::vector<T>& items) {
    out.begin_array();
    for (const T& item : items) write(out, item);
    out.end_array();
}

template <class T>
void write(JsonWriter& out, const Paged<T>& page) {
    out.begin_object();
    out.key("items");
    write(out, page.items);
    out.key("total");
    out.number(page.total);
    out.key("next_cursor");
    if (page.has_next) {
        out.string(page.next_cursor);
    } else {
        out.null();
    }
    out.end_object();
}

// `{"error": {"kind": kind, "message": message, "suggestions": [...]}}`
std::string error_json(const char* kind, const std::string& message,
                       const std::vector<std::string>& suggestions) {
    JsonWriter out;
    out.begin_object();
    out.key("error");
    out.begin_object();
    out.key("kind");
    out.string(kind);
    out.key("message");
    out.string(message);
    out.key("suggestions");
    write(out, suggestions);
    out.end_object();
    out.end_object();
    return out.take();
}

} // namespace

std::string to_json(const SubcktText& answer) {
    JsonWriter out;
    out.begin_object();
    out.key("name");
    out.string(answer.name);
    out.key("loc");
    write(out, answer.loc);
    out.key("first_line");
    out.number(answer.first_line);
    out.key("lines");
    write(out, answer.lines);
    out.key("caveats");
    write(out, answer.caveats);
    out.end_object();
    return out.take();
}

std::string to_json(const QueryError& error) {
    return error_json(kind_name(error.kind), error.message, error.suggestions);
}

std::string to_json(const LoadError& error) {
    const char* kind = error.kind == LoadError::Kind::Io ? "io" : "no_top_level";
    return error_json(kind, error.message, {});
}

} // namespace spice::query
