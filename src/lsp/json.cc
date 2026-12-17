// The JSON value, its reader (RFC 8259, nothing more), and its writer.
#include "lsp/json.h"

#include <charconv>
#include <cmath>
#include <cstring>
#include <cstdlib>

namespace spice::lsp {

namespace {

// The most arrays and objects inside each other
constexpr int kMaxDepth = 128;
// Past it, a double does not hold every integer
constexpr double kExactDouble = 9007199254740992.0;

// Whether the 8 bytes at `bytes` are all ASCII characters that a string holds
// as they are: no quote, backslash or control character
bool is_plain(const char* bytes) {
    constexpr std::uint64_t kOnes = 0x0101010101010101;
    constexpr std::uint64_t kHighs = 0x8080808080808080;
    std::uint64_t word = 0;
    std::memcpy(&word, bytes, sizeof word);
    if ((word & kHighs) != 0) return false;
    // (with every byte below 0x80, a subtraction sets the high bit of a byte
    // only where a byte is below what is taken from it)
    std::uint64_t quote = word ^ (kOnes * '"');
    std::uint64_t backslash = word ^ (kOnes * '\\');
    return (((word - kOnes * 0x20) | (quote - kOnes) | (backslash - kOnes)) & kHighs) == 0;
}

bool is_digit(char c) { return c >= '0' && c <= '9'; }

// The length of the UTF-8 character at byte `at` of `text`; 0 when the bytes
// there are not one (also an overlong form, a surrogate, or past U+10FFFF)
std::size_t utf8_length(std::string_view text, std::size_t at) {
    auto byte = [&](std::size_t k) {
        return at + k < text.size() ? static_cast<unsigned char>(text[at + k]) : 0u;
    };
    auto follows = [&](std::size_t k) { return (byte(k) & 0xC0u) == 0x80u; };
    unsigned lead = byte(0);
    if (lead < 0x80) return 1;
    if (lead >= 0xC2 && lead <= 0xDF) return follows(1) ? 2 : 0;
    if (lead >= 0xE0 && lead <= 0xEF) {
        unsigned second = byte(1);
        if (lead == 0xE0 && second < 0xA0) return 0;
        if (lead == 0xED && second >= 0xA0) return 0;
        return follows(1) && follows(2) ? 3 : 0;
    }
    if (lead >= 0xF0 && lead <= 0xF4) {
        unsigned second = byte(1);
        if (lead == 0xF0 && second < 0x90) return 0;
        if (lead == 0xF4 && second >= 0x90) return 0;
        return follows(1) && follows(2) && follows(3) ? 4 : 0;
    }
    return 0;
}

void append_utf8(std::string& out, std::uint32_t c) {
    if (c < 0x80) {
        out += static_cast<char>(c);
    } else if (c < 0x800) {
        out += static_cast<char>(0xC0 | (c >> 6));
        out += static_cast<char>(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        out += static_cast<char>(0xE0 | (c >> 12));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (c >> 18));
        out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
    }
}

} // namespace

// Reads one value from a text, failing at the first byte that JSON does not
// allow there.
class Reader {
  public:
    explicit Reader(std::string_view text) : text_(text) {}

    bool read_all(Value& value) {
        if (!read(value, 0)) return false;
        skip_space();
        return at_ == text_.size();
    }

  private:
    bool read(Value& value, int depth) {
        skip_space();
        if (at_ == text_.size()) return false;
        switch (text_[at_]) {
        case '{': return depth < kMaxDepth && read_object(value, depth + 1);
        case '[': return depth < kMaxDepth && read_array(value, depth + 1);
        case '"': value.kind_ = Value::Kind::String; return read_string(value.text_);
        case 't': value.kind_ = Value::Kind::Boolean; value.boolean_ = true; return word("true");
        case 'f': value.kind_ = Value::Kind::Boolean; return word("false");
        case 'n': return word("null");
        default: value.kind_ = Value::Kind::Number; return read_number(value.text_);
        }
    }

    bool read_object(Value& value, int depth) {
        value.kind_ = Value::Kind::Object;
        ++at_;
        skip_space();
        if (take('}')) return true;
        for (;;) {
            skip_space();
            std::pair<std::string, Value> member;
            if (at_ == text_.size() || text_[at_] != '"' || !read_string(member.first)) {
                return false;
            }
            skip_space();
            if (!take(':') || !read(member.second, depth)) return false;
            value.members_.push_back(std::move(member));
            skip_space();
            if (take('}')) return true;
            if (!take(',')) return false;
        }
    }

    bool read_array(Value& value, int depth) {
        value.kind_ = Value::Kind::Array;
        ++at_;
        skip_space();
        if (take(']')) return true;
        for (;;) {
            value.elements_.emplace_back();
            if (!read(value.elements_.back(), depth)) return false;
            skip_space();
            if (take(']')) return true;
            if (!take(',')) return false;
        }
    }

    bool read_string(std::string& out) {
        ++at_;
        for (;;) {
            std::size_t run = at_;
            while (at_ + 8 <= text_.size() && is_plain(text_.data() + at_)) at_ += 8;
            while (at_ < text_.size()) {
                unsigned char c = static_cast<unsigned char>(text_[at_]);
                if (c == '"' || c == '\\' || c < 0x20 || c >= 0x80) break;
                ++at_;
            }
            out.append(text_, run, at_ - run);
            if (at_ == text_.size()) return false;
            unsigned char c = static_cast<unsigned char>(text_[at_]);
            if (c == '"') {
                ++at_;
                return true;
            }
            if (c < 0x20) return false;
            if (c == '\\') {
                if (!read_escape(out)) return false;
                continue;
            }
            std::size_t length = utf8_length(text_, at_);
            if (length == 0) return false;
            out.append(text_, at_, length);
            at_ += length;
        }
    }

    bool read_escape(std::string& out) {
        ++at_;
        if (at_ == text_.size()) return false;
        char c = text_[at_++];
        switch (c) {
        case '"': out += '"'; return true;
        case '\\': out += '\\'; return true;
        case '/': out += '/'; return true;
        case 'b': out += '\b'; return true;
        case 'f': out += '\f'; return true;
        case 'n': out += '\n'; return true;
        case 'r': out += '\r'; return true;
        case 't': out += '\t'; return true;
        case 'u': break;
        default: return false;
        }
        std::uint32_t unit = 0;
        if (!read_hex(unit)) return false;
        if (unit >= 0xDC00 && unit <= 0xDFFF) return false;
        if (unit >= 0xD800 && unit <= 0xDBFF) {
            std::uint32_t low = 0;
            if (!take('\\') || !take('u') || !read_hex(low)) return false;
            if (low < 0xDC00 || low > 0xDFFF) return false;
            unit = 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00);
        }
        append_utf8(out, unit);
        return true;
    }

    bool read_hex(std::uint32_t& unit) {
        for (int k = 0; k < 4; ++k) {
            if (at_ == text_.size()) return false;
            char c = text_[at_++];
            std::uint32_t digit = 0;
            if (is_digit(c)) {
                digit = static_cast<std::uint32_t>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                digit = static_cast<std::uint32_t>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                digit = static_cast<std::uint32_t>(c - 'A' + 10);
            } else {
                return false;
            }
            unit = unit * 16 + digit;
        }
        return true;
    }

    // -?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?
    bool read_number(std::string& out) {
        std::size_t start = at_;
        take('-');
        if (take('0')) {
            // (no digit after a leading zero)
        } else if (!digits()) {
            return false;
        }
        if (take('.') && !digits()) return false;
        if (take('e') || take('E')) {
            if (!take('+')) take('-');
            if (!digits()) return false;
        }
        out.assign(text_, start, at_ - start);
        return true;
    }

    bool digits() {
        std::size_t start = at_;
        while (at_ < text_.size() && is_digit(text_[at_])) ++at_;
        return at_ > start;
    }

    bool word(std::string_view name) {
        if (text_.substr(at_, name.size()) != name) return false;
        at_ += name.size();
        return true;
    }

    bool take(char c) {
        if (at_ == text_.size() || text_[at_] != c) return false;
        ++at_;
        return true;
    }

    void skip_space() {
        while (at_ < text_.size()) {
            char c = text_[at_];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') return;
            ++at_;
        }
    }

    std::string_view text_;
    std::size_t at_ = 0;
};

namespace {

// What a member or an element that is not there reads as
const Value& missing() {
    static const Value null;
    return null;
}

} // namespace

const Value& Value::operator[](std::string_view key) const {
    for (auto member = members_.rbegin(); member != members_.rend(); ++member) {
        if (member->first == key) return member->second;
    }
    return missing();
}

const Value& Value::operator[](std::size_t k) const {
    return k < elements_.size() ? elements_[k] : missing();
}

bool Value::has(std::string_view key) const {
    for (const auto& member : members_) {
        if (member.first == key) return true;
    }
    return false;
}

std::optional<bool> Value::boolean() const {
    if (kind_ != Kind::Boolean) return std::nullopt;
    return boolean_;
}

std::optional<std::uint64_t> Value::natural() const {
    if (kind_ != Kind::Number) return std::nullopt;
    std::uint64_t found = 0;
    const char* end = text_.data() + text_.size();
    std::from_chars_result read = std::from_chars(text_.data(), end, found);
    if (read.ec != std::errc() || read.ptr != end) return std::nullopt;
    return found;
}

std::optional<double> Value::number() const {
    if (kind_ != Kind::Number) return std::nullopt;
    return std::strtod(text_.c_str(), nullptr);
}

const std::string* Value::string() const { return kind_ == Kind::String ? &text_ : nullptr; }

const std::vector<Value>& Value::elements() const { return elements_; }

std::string Value::take_string() { return kind_ == Kind::String ? std::move(text_) : ""; }

bool Value::operator==(const Value& other) const {
    if (kind_ != other.kind_) return false;
    switch (kind_) {
    case Kind::Null: return true;
    case Kind::Boolean: return boolean_ == other.boolean_;
    case Kind::String: return text_ == other.text_;
    case Kind::Array: return elements_ == other.elements_;
    case Kind::Number:
        if (natural() || other.natural()) return natural() == other.natural();
        return number() == other.number();
    case Kind::Object:
        if (members_.size() != other.members_.size()) return false;
        for (const auto& member : members_) {
            if (!other.has(member.first) || other[member.first] != member.second) return false;
        }
        return true;
    }
    return false;
}

bool parse_json(std::string_view text, Value& value) {
    value = Value();
    Reader reader(text);
    if (reader.read_all(value)) return true;
    value = Value();
    return false;
}

void write(query::JsonWriter& json, const Value& value) {
    switch (value.kind()) {
    case Value::Kind::Null: json.null(); break;
    case Value::Kind::Boolean: json.boolean(*value.boolean()); break;
    case Value::Kind::String: json.string(*value.string()); break;
    case Value::Kind::Number:
        if (std::optional<std::uint64_t> natural = value.natural()) {
            json.number(*natural);
        } else if (double real = *value.number(); real < 0 && real > -kExactDouble &&
                                                  real == std::trunc(real)) {
            json.integer(static_cast<std::int64_t>(real));
        } else {
            json.real(*value.number());
        }
        break;
    case Value::Kind::Array:
        json.begin_array();
        for (const Value& element : value.elements()) write(json, element);
        json.end_array();
        break;
    case Value::Kind::Object:
        json.begin_object();
        for (const auto& member : value.members()) {
            json.key(member.first);
            write(json, member.second);
        }
        json.end_object();
        break;
    }
}

std::string to_json(const Value& value) {
    query::JsonWriter json;
    write(json, value);
    return json.take();
}

} // namespace spice::lsp
