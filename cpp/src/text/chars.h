// Characters: the classes of the parser (key, name, formula) and the
// helpers that read text one character at a time.
//
// The text of a file is always valid UTF-8 (see decode.h). Almost every
// character of a netlist is ASCII, so each class is a table of 128 entries;
// a character from U+0080 is looked up in the Unicode tables.
#pragma once

#include <cstddef>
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
// `s` with its ASCII letters in lower case: the form in which names are
// compared and kept as keys.
std::string ascii_lower(std::string_view s);
// Space, tab and CR: the white space inside a line.
inline bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r'; }
// The index of the first byte of `s` from `at` that is not a space.
inline std::size_t after_spaces(std::string_view s, std::size_t at) {
    while (at < s.size() && is_space(s[at])) ++at;
    return at;
}

// Whether `a` and `b` are the same text when the case of the ASCII letters
// does not count.
bool equals_ignore_case(std::string_view a, std::string_view b);

// Whether `word` is one of `words` (lower case), in any ASCII letter case.
bool is_one_of(std::string_view word, std::initializer_list<std::string_view> words);

// Whether `s` starts with `prefix` (lower case) in any ASCII letter case.
bool starts_with_ignore_case(std::string_view s, std::string_view prefix);

inline bool starts_with(std::string_view s, char c) {
    return !s.empty() && s.front() == c;
}
inline bool starts_with(std::string_view s, std::string_view prefix) {
    return s.substr(0, prefix.size()) == prefix;
}
// Whether `s` starts with one of the characters of `set`.
inline bool starts_with_any(std::string_view s, std::string_view set) {
    return !s.empty() && set.find(s.front()) != kNotFound;
}

// ---------------------------------------------------------------- Unicode

// One character of a text: its code point and its length in bytes.
struct Char {
    char32_t code = 0;
    std::size_t len = 0;
};

// The first character of `s`, which is not empty.
Char first_char(std::string_view s);
// The last character of `s`, which is not empty.
Char last_char(std::string_view s);

bool is_alphabetic(char32_t c);
bool is_numeric(char32_t c);
bool is_whitespace(char32_t c);
inline bool is_alphanumeric(char32_t c) { return is_alphabetic(c) || is_numeric(c); }

// A character that stands for a byte that is not UTF-8 (see decode.h).
inline bool is_raw_byte(char32_t c) { return c >= 0xF780 && c <= 0xF7FF; }
// Such a character, or U+FFFD. It stays in its name, so the statement is
// kept.
inline bool is_unread(char32_t c) { return c == 0xFFFD || is_raw_byte(c); }

// Whether `s` starts with a letter (of any alphabet) or `_`.
bool starts_with_letter_or_underscore(std::string_view s);

// `s` without the white space (of Unicode) at its start, or at its end.
std::string_view trim_start(std::string_view s);
std::string_view trim_end(std::string_view s);
// `s` without the spaces, tabs and CRs at its start.
inline std::string_view trim_spaces_start(std::string_view s) {
    return s.substr(after_spaces(s, 0));
}

// ---------------------------------------------------------------- classes

// The length of the character at the start of `s` when it is in the class,
// else 0 (also for an empty `s`).

// A key: a letter, a digit or `_`.
std::size_t key_char_len(std::string_view s);
// An expression without quotes: a letter, a digit, or one of `/_.+-*^:`.
std::size_t formula_char_len(std::string_view s);
// A word character: a letter, a digit, or one of `_.$`.
std::size_t word_char_len(std::string_view s);

// The length of the run of key characters at the start of `s`.
std::size_t key_run_len(std::string_view s);
// The length of the run of formula characters at the start of `s`.
std::size_t formula_run_len(std::string_view s);
// The length of the run of name characters at the start of `s`: a letter,
// a digit, or one of `/_.+-*^:@%#[]<>!|~`. With `with_dollar`, a `$` is a
// name character too.
std::size_t name_run_len(std::string_view s, bool with_dollar);

} // namespace spice
