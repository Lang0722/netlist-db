// The character classes of the parser (key, name, formula) and helpers that
// read valid UTF-8 text one character at a time. ASCII goes through tables;
// from U+0080 the Unicode tables are searched.
#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>

namespace spice {

constexpr std::size_t kNotFound = std::string_view::npos;

// ------------------------------------------------------------------ ASCII

inline bool is_ascii_digit(char c) { return c >= '0' && c <= '9'; }
inline bool is_ascii_letter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
inline char ascii_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}
// The form in which names are compared and kept as keys
std::string ascii_lower(std::string_view s);
// `text` between backticks, as a message writes a name
std::string ticked(std::string_view text);
// The white space inside a line
inline bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r'; }
inline std::size_t after_spaces(std::string_view s, std::size_t at) {
    while (at < s.size() && is_space(s[at])) ++at;
    return at;
}

// ASCII letter case is ignored
bool equals_ignore_case(std::string_view a, std::string_view b);

// ---- the names of nodes and elements. HSPICE takes each `\` before a character that is no
// letter, no digit and no blank out of them: `Q\[1\]` is `Q[1]`, and `n\b` keeps its `\` (decks
// `name_backslash*`, `name_escape*`). The name of a subckt or a model keeps every `\`.

// Whether the character of `name` at `k` is such a `\`
inline bool is_escape(std::string_view name, std::size_t k) {
    if (name[k] != '\\' || k + 1 == name.size()) return false;
    const char next = name[k + 1];
    return next > ' ' && next < 0x7F && !is_ascii_letter(next) && !is_ascii_digit(next);
}
std::string without_escapes(std::string_view name);
// The same in lower case, which each spelling of a name has
std::string name_key(std::string_view name);
void name_key(std::string_view name, std::string& key); // into a buffer
bool same_name(std::string_view a, std::string_view b);

// FNV-1a of the `name_key`, continued from `hash`: that of the text before it
constexpr std::uint64_t kNameHashStart = 0xcbf29ce484222325;
inline std::uint64_t name_hash(std::string_view name, std::uint64_t hash = kNameHashStart) {
    for (std::size_t k = 0; k < name.size(); ++k) {
        if (is_escape(name, k)) ++k;
        hash = (hash ^ static_cast<unsigned char>(ascii_lower(name[k]))) * 0x100000001b3;
    }
    return hash;
}

// `words` in lower case, `word` in any ASCII letter case
bool is_one_of(std::string_view word, std::initializer_list<std::string_view> words);

// `prefix` in lower case, `s` in any ASCII letter case
bool starts_with_ignore_case(std::string_view s, std::string_view prefix);

inline bool starts_with(std::string_view s, char c) {
    return !s.empty() && s.front() == c;
}
inline bool starts_with(std::string_view s, std::string_view prefix) {
    return s.substr(0, prefix.size()) == prefix;
}
inline bool starts_with_any(std::string_view s, std::string_view set) {
    return !s.empty() && set.find(s.front()) != kNotFound;
}

// ---------------------------------------------------------------- Unicode

struct Char {
    char32_t code = 0;
    std::size_t len = 0; // in bytes
};

// `s` must not be empty
Char first_char(std::string_view s);
Char last_char(std::string_view s);

bool is_alphabetic(char32_t c);
bool is_numeric(char32_t c);
bool is_whitespace(char32_t c);
inline bool is_alphanumeric(char32_t c) { return is_alphabetic(c) || is_numeric(c); }

// A character that stands for a byte that is not UTF-8 (see decode.h)
inline bool is_raw_byte(char32_t c) { return c >= 0xF780 && c <= 0xF7FF; }
// Such a character or U+FFFD: it stays in its name, so the statement is kept
inline bool is_unread(char32_t c) { return c == 0xFFFD || is_raw_byte(c); }

// A letter of any alphabet, or `_`
bool starts_with_letter_or_underscore(std::string_view s);

// Trim Unicode white space
std::string_view trim_start(std::string_view s);
std::string_view trim_end(std::string_view s);
inline std::string_view trim(std::string_view s) { return trim_end(trim_start(s)); }

// Whether `c` is a later byte of a UTF-8 character
inline bool continues_character(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }
// The line of `text` that holds the byte `at`, without white space around
// it, cut to 120 characters (`...` added)
std::string line_at(std::string_view text, std::size_t at);
inline std::string_view trim_spaces_start(std::string_view s) {
    return s.substr(after_spaces(s, 0));
}

// ---------------------------------------------------------------- classes

// `*_char_len`: the byte length of the character at the start of `s` when it
// is in the class, else 0. `*_run_len`: the length of the run of them.

// A key: a letter, a digit or `_`
std::size_t key_char_len(std::string_view s);
// An expression without quotes: a letter, a digit, or one of `/_.+-*^:`
std::size_t formula_char_len(std::string_view s);
// A letter, a digit, or one of `_.$\`: of the word before a `$`
std::size_t word_char_len(std::string_view s);

std::size_t key_run_len(std::string_view s);
std::size_t formula_run_len(std::string_view s);
// A name: a letter, a digit, one of `/_.+-*^:@%#[]<>!|~&?;\`, and `$` when
// `with_dollar` (table 3 of IBIS-ISS 1.0, the part of HSPICE that Synopsys
// published; the `\` of `\$93` and `u\[6\].b`, names that tools write). Any
// character that an `is_escape` is before is one too: `n\(b`.
std::size_t name_run_len(std::string_view s, bool with_dollar);

// -------------------------------------------------------------- comments

// Whether a `$` at `end` of `s`, outside quotes, is in a name: the word before
// it starts with a letter or a `\` (`\$93`). After a number, a `$` starts a
// comment (`l=1u$ w=9u`). `named` is 0, or the offset after an earlier `$` that is in a name:
// the search for the start of the word stops there, so that many `$` in a
// word take linear time.
bool dollar_in_name(std::string_view s, std::size_t named, std::size_t end);

// Follows the quotes of a text, one character after the other. HSPICE reads `"` as `'` (decks
// `pulse_quotes_star`, `quotes_dollar_double`).
struct Quotes {
    char open = 0; // the quote that is open, or 0

    // Whether `c`, the next character, is a quote or inside quotes
    bool hold(char c) {
        if (open == 0 && c != '\'' && c != '"') return false;
        if (open == 0) {
            open = c;
        } else if (c == open) {
            open = 0;
        }
        return true;
    }
};

// Where the `$` comment of `line` starts, outside quotes and not in a name;
// kNotFound when it has none. `quotes` goes in as the state at the start and
// comes out as the state at the comment or at the end of the line.
std::size_t dollar_comment(std::string_view line, Quotes& quotes);

} // namespace spice
