#include "text/chars.h"

#include <algorithm>
#include <array>
#include <iterator>

namespace spice {

namespace {

struct CodeRange {
    char32_t first;
    char32_t last;
};

#include "text/unicode_tables.inc"

// `ranges` are sorted
template <std::size_t N>
bool in_ranges(const CodeRange (&ranges)[N], char32_t c) {
    const CodeRange* end = std::end(ranges);
    const CodeRange* it = std::upper_bound(
        std::begin(ranges), end, c,
        [](char32_t value, const CodeRange& range) { return value < range.first; });
    return it != std::begin(ranges) && c <= (it - 1)->last;
}

// One entry per byte; those from 0x80 are false
using AsciiSet = std::array<bool, 256>;

// The ASCII letters and digits, and `others`
constexpr AsciiSet ascii_set(std::string_view others) {
    AsciiSet set{};
    for (char c = '0'; c <= '9'; ++c) set[static_cast<unsigned char>(c)] = true;
    for (char c = 'a'; c <= 'z'; ++c) set[static_cast<unsigned char>(c)] = true;
    for (char c = 'A'; c <= 'Z'; ++c) set[static_cast<unsigned char>(c)] = true;
    for (char c : others) set[static_cast<unsigned char>(c)] = true;
    return set;
}

constexpr AsciiSet kKeySet = ascii_set("_");
constexpr AsciiSet kNameSet = ascii_set("/_.+-*^:@%#[]<>!|~&?;\\");
constexpr AsciiSet kNameDollarSet = ascii_set("/_.+-*^:@%#[]<>!|~&?;\\$");
constexpr AsciiSet kFormulaSet = ascii_set("/_.+-*^:");
constexpr AsciiSet kWordSet = ascii_set("_.$\\");

bool is_ascii(char c) { return static_cast<unsigned char>(c) < 0x80; }

// From U+0080 the class is the letters and digits, and with `unread` the
// unread characters.
std::size_t class_char_len(std::string_view s, const AsciiSet& set, bool unread) {
    if (s.empty()) return 0;
    if (is_ascii(s.front())) return set[static_cast<unsigned char>(s.front())] ? 1 : 0;
    Char c = first_char(s);
    return (is_alphanumeric(c.code) || (unread && is_unread(c.code))) ? c.len : 0;
}

std::size_t class_run_len(std::string_view s, const AsciiSet& set, bool unread) {
    std::size_t at = 0;
    for (;;) {
        // This loop reads almost every byte of a netlist: keep it small.
        while (at < s.size() && set[static_cast<unsigned char>(s[at])]) ++at;
        if (at == s.size() || is_ascii(s[at])) return at;
        std::size_t len = class_char_len(s.substr(at), set, unread);
        if (len == 0) return at;
        at += len;
    }
}

} // namespace

std::string ticked(std::string_view text) { return "`" + std::string(text) + "`"; }

std::string ascii_lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = ascii_lower(c);
    return out;
}

std::string without_escapes(std::string_view name) {
    std::string out;
    out.reserve(name.size());
    for (std::size_t k = 0; k < name.size(); ++k) {
        if (is_escape(name, k)) ++k;
        out.push_back(name[k]);
    }
    return out;
}

void name_key(std::string_view name, std::string& key) {
    key.assign(name);
    if (key.find('\\') != std::string::npos) key = without_escapes(name);
    for (char& c : key) c = ascii_lower(c);
}

std::string name_key(std::string_view name) {
    std::string key;
    name_key(name, key);
    return key;
}

bool same_name(std::string_view a, std::string_view b) {
    if (equals_ignore_case(a, b)) return true;
    if (a.find('\\') == kNotFound && b.find('\\') == kNotFound) return false;
    return name_key(a) == name_key(b);
}

bool equals_ignore_case(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t k = 0; k < a.size(); ++k) {
        if (ascii_lower(a[k]) != ascii_lower(b[k])) return false;
    }
    return true;
}

bool is_one_of(std::string_view word, std::initializer_list<std::string_view> words) {
    for (std::string_view w : words) {
        if (equals_ignore_case(word, w)) return true;
    }
    return false;
}

bool starts_with_ignore_case(std::string_view s, std::string_view prefix) {
    return s.size() >= prefix.size() && equals_ignore_case(s.substr(0, prefix.size()), prefix);
}

Char first_char(std::string_view s) {
    auto byte = [&](std::size_t k) { return static_cast<unsigned char>(s[k]); };
    unsigned char b0 = byte(0);
    if (b0 < 0x80) return {b0, 1};
    if (b0 < 0xE0 && s.size() >= 2) {
        return {static_cast<char32_t>((b0 & 0x1F) << 6 | (byte(1) & 0x3F)), 2};
    }
    if (b0 < 0xF0 && s.size() >= 3) {
        return {static_cast<char32_t>((b0 & 0x0F) << 12 | (byte(1) & 0x3F) << 6 |
                                      (byte(2) & 0x3F)),
                3};
    }
    if (s.size() >= 4) {
        return {static_cast<char32_t>((b0 & 0x07) << 18 | (byte(1) & 0x3F) << 12 |
                                      (byte(2) & 0x3F) << 6 | (byte(3) & 0x3F)),
                4};
    }
    // Not reached for valid UTF-8
    return {0xFFFD, 1};
}

Char last_char(std::string_view s) {
    std::size_t start = s.size() - 1;
    // Bytes 10xxxxxx continue a character
    while (start > 0 && (static_cast<unsigned char>(s[start]) & 0xC0) == 0x80) --start;
    return first_char(s.substr(start));
}

bool is_alphabetic(char32_t c) {
    if (c < 0x80) return is_ascii_letter(static_cast<char>(c));
    return in_ranges(kAlphabetic, c);
}

bool is_numeric(char32_t c) {
    if (c < 0x80) return is_ascii_digit(static_cast<char>(c));
    return in_ranges(kNumeric, c);
}

bool is_whitespace(char32_t c) {
    if (c < 0x80) return c == ' ' || (c >= '\t' && c <= '\r');
    return in_ranges(kWhitespace, c);
}

bool starts_with_letter_or_underscore(std::string_view s) {
    if (s.empty()) return false;
    return s.front() == '_' || is_alphabetic(first_char(s).code);
}

std::string_view trim_start(std::string_view s) {
    while (!s.empty()) {
        Char c = first_char(s);
        if (!is_whitespace(c.code)) break;
        s.remove_prefix(c.len);
    }
    return s;
}

std::string_view trim_end(std::string_view s) {
    while (!s.empty()) {
        Char c = last_char(s);
        if (!is_whitespace(c.code)) break;
        s.remove_suffix(c.len);
    }
    return s;
}

std::string line_at(std::string_view text, std::size_t at) {
    constexpr std::size_t kLineMax = 120;
    if (at > text.size()) at = text.size();
    std::size_t start = at == 0 ? std::string_view::npos : text.rfind('\n', at - 1);
    start = start == std::string_view::npos ? 0 : start + 1;
    std::size_t end = text.find('\n', at);
    if (end == std::string_view::npos) end = text.size();
    std::string_view line = trim(text.substr(start, end - start));
    std::size_t cut = 0;
    std::size_t characters = 0;
    while (cut < line.size() && characters < kLineMax) {
        ++cut;
        while (cut < line.size() && continues_character(line[cut])) ++cut;
        ++characters;
    }
    if (cut == line.size()) return std::string(line);
    return std::string(line.substr(0, cut)) + "...";
}

std::size_t key_char_len(std::string_view s) { return class_char_len(s, kKeySet, false); }
std::size_t formula_char_len(std::string_view s) { return class_char_len(s, kFormulaSet, true); }
std::size_t word_char_len(std::string_view s) { return class_char_len(s, kWordSet, false); }

std::size_t key_run_len(std::string_view s) { return class_run_len(s, kKeySet, false); }
std::size_t formula_run_len(std::string_view s) { return class_run_len(s, kFormulaSet, true); }
std::size_t name_run_len(std::string_view s, bool with_dollar) {
    const AsciiSet& set = with_dollar ? kNameDollarSet : kNameSet;
    std::size_t len = class_run_len(s, set, true);
    while (len > 0 && len < s.size() && is_escape(s, len - 1)) {
        ++len;
        len += class_run_len(s.substr(len), set, true);
    }
    return len;
}

bool dollar_in_name(std::string_view s, std::size_t named, std::size_t end) {
    const std::string_view text = s.substr(named, end - named);
    // The word: the letters, digits, `_`, `.`, `$` and `\` at the end of `text`
    std::size_t word_start = text.size();
    while (word_start > 0) {
        Char c = last_char(text.substr(0, word_start));
        if (word_char_len(text.substr(word_start - c.len)) == 0) break;
        word_start -= c.len;
    }
    const std::string_view word = text.substr(word_start);
    return (named > 0 && word.size() == text.size()) || starts_with(word, '\\') ||
           starts_with_letter_or_underscore(word);
}

std::size_t dollar_comment(std::string_view line, bool& in_quote) {
    std::size_t named = 0;
    for (std::size_t at = 0; at < line.size(); ++at) {
        if (line[at] == '\'') {
            in_quote = !in_quote;
        } else if (line[at] == '$' && !in_quote) {
            if (!dollar_in_name(line, named, at)) return at;
            named = at + 1;
        }
    }
    return kNotFound;
}

} // namespace spice
