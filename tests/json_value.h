// A JSON value read from a text: the tests read the kept JSON files of the
// golden corpus and of the kits, and the JSON that the engine writes.
#pragma once

#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class Json {
  public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    // The value of `text`; false when it is not one JSON value
    static bool parse(std::string_view text, Json& value) {
        Reader reader{text, 0};
        if (!reader.value(value)) return false;
        reader.space();
        return reader.at == text.size();
    }

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::Null; }

    // The item `key` of an object; null when there is none
    const Json& operator[](std::string_view key) const {
        for (const auto& item : items_) {
            if (item.first == key) return item.second;
        }
        return null_value();
    }
    // The item `k` of an array; null when there is none
    const Json& operator[](std::size_t k) const {
        return type_ == Type::Array && k < items_.size() ? items_[k].second : null_value();
    }
    // An object holds `key` (its value can be null)
    bool has(std::string_view key) const {
        for (const auto& item : items_) {
            if (item.first == key) return true;
        }
        return false;
    }

    std::optional<double> number() const {
        return type_ == Type::Number ? std::optional<double>(number_) : std::nullopt;
    }
    // A number that is a whole number of 0 or more
    std::optional<std::uint64_t> u64() const {
        if (type_ != Type::Number || number_ < 0 || number_ >= 1.8e19) return std::nullopt;
        const auto whole = static_cast<std::uint64_t>(number_);
        return static_cast<double>(whole) == number_ ? std::optional<std::uint64_t>(whole)
                                                     : std::nullopt;
    }
    std::optional<std::string> string() const {
        return type_ == Type::String ? std::optional<std::string>(text_) : std::nullopt;
    }
    std::optional<bool> boolean() const {
        return type_ == Type::Bool ? std::optional<bool>(boolean_) : std::nullopt;
    }
    // The items of an array (empty for another value)
    std::vector<const Json*> array() const {
        std::vector<const Json*> out;
        if (type_ != Type::Array) return out;
        for (const auto& item : items_)
            out.push_back(&item.second);
        return out;
    }
    // The items of an object, in the order of the text (empty for another value)
    const std::vector<std::pair<std::string, Json>>& object() const {
        static const std::vector<std::pair<std::string, Json>> none;
        return type_ == Type::Object ? items_ : none;
    }

  private:
    static const Json& null_value() {
        static const Json null;
        return null;
    }

    struct Reader {
        std::string_view text;
        std::size_t at;

        void space() {
            while (at < text.size() &&
                   (text[at] == ' ' || text[at] == '\n' || text[at] == '\r' || text[at] == '\t')) {
                ++at;
            }
        }
        bool word(std::string_view w) {
            if (text.substr(at, w.size()) != w) return false;
            at += w.size();
            return true;
        }
        bool value(Json& out) {
            space();
            if (at >= text.size()) return false;
            const char c = text[at];
            if (c == '{') return object(out);
            if (c == '[') return array(out);
            if (c == '"') {
                out.type_ = Type::String;
                return string(out.text_);
            }
            if (word("null")) return true;
            if (word("true")) return boolean(out, true);
            if (word("false")) return boolean(out, false);
            return number(out);
        }
        static bool boolean(Json& out, bool value) {
            out.type_ = Type::Bool;
            out.boolean_ = value;
            return true;
        }
        bool number(Json& out) {
            const std::string digits(text.substr(at, 64));
            char* end = nullptr;
            out.number_ = std::strtod(digits.c_str(), &end);
            if (end == digits.c_str()) return false;
            at += static_cast<std::size_t>(end - digits.c_str());
            out.type_ = Type::Number;
            return true;
        }
        static void append_utf8(std::string& out, std::uint32_t code) {
            if (code < 0x80) {
                out += static_cast<char>(code);
            } else if (code < 0x800) {
                out += static_cast<char>(0xC0 | (code >> 6));
                out += static_cast<char>(0x80 | (code & 0x3F));
            } else if (code < 0x10000) {
                out += static_cast<char>(0xE0 | (code >> 12));
                out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (code & 0x3F));
            } else {
                out += static_cast<char>(0xF0 | (code >> 18));
                out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
                out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (code & 0x3F));
            }
        }
        bool hex4(std::uint32_t& code) {
            if (at + 4 > text.size()) return false;
            code = static_cast<std::uint32_t>(
                std::strtoul(std::string(text.substr(at, 4)).c_str(), nullptr, 16));
            at += 4;
            return true;
        }
        bool string(std::string& out) {
            ++at; // the opening quote
            while (at < text.size() && text[at] != '"') {
                if (text[at] != '\\') {
                    out += text[at++];
                    continue;
                }
                if (++at >= text.size()) return false;
                const char escape = text[at++];
                switch (escape) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'u': {
                    std::uint32_t code = 0;
                    if (!hex4(code)) return false;
                    if (code >= 0xD800 && code < 0xDC00 && word("\\u")) {
                        std::uint32_t low = 0;
                        if (!hex4(low)) return false;
                        code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                    }
                    append_utf8(out, code);
                    break;
                }
                default: out += escape;
                }
            }
            if (at >= text.size()) return false;
            ++at; // the closing quote
            return true;
        }
        bool array(Json& out) {
            out.type_ = Type::Array;
            ++at;
            space();
            if (word("]")) return true;
            do {
                out.items_.emplace_back();
                if (!value(out.items_.back().second)) return false;
                space();
            } while (word(","));
            return word("]");
        }
        bool object(Json& out) {
            out.type_ = Type::Object;
            ++at;
            space();
            if (word("}")) return true;
            do {
                space();
                out.items_.emplace_back();
                if (at >= text.size() || text[at] != '"' || !string(out.items_.back().first)) {
                    return false;
                }
                space();
                if (!word(":") || !value(out.items_.back().second)) return false;
                space();
            } while (word(","));
            return word("}");
        }
    };

    Type type_ = Type::Null;
    bool boolean_ = false;
    double number_ = 0;
    std::string text_;
    // The items of an array (with empty keys) or of an object
    std::vector<std::pair<std::string, Json>> items_;
};
