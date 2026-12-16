#include "query/text.h"

#include <algorithm>
#include <cstdint>

#include "scan/number.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string_view;

constexpr std::size_t npos = string_view::npos;
// The longest statement text quoted in a diagnostic, in characters
constexpr std::size_t kQuoteMax = 120;

bool is_blank(char c) { return c == ' ' || c == '\t'; }

// The white space of ASCII
bool is_ascii_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

std::size_t skip_blanks(string_view text, std::size_t at) {
    while (at < text.size() && is_blank(text[at])) ++at;
    return at;
}

// `at` moved back over the blanks before it
std::size_t before_blanks(string_view text, std::size_t at) {
    while (at > 0 && is_blank(text[at - 1])) --at;
    return at;
}

// The place of the line break that ends the line of `at`, or the size
std::size_t line_end(string_view text, std::size_t at) {
    std::size_t end = text.find('\n', std::min(at, text.size()));
    return end == npos ? text.size() : end;
}

// The first of `text` up to its first `c`, and the rest after that `c`
// (`more` is false when there is no `c`)
string_view split_at(string_view& text, char c, bool& more) {
    std::size_t at = text.find(c);
    more = at != npos;
    string_view first = text.substr(0, at);
    text = more ? text.substr(at + 1) : string_view();
    return first;
}

// Whether `c` is a byte of a UTF-8 character after its first
bool continues_character(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }

// `at`, moved back into `text` and to the start of a character
std::size_t character_start(string_view text, std::size_t at) {
    at = std::min(at, text.size());
    while (at > 0 && at < text.size() && continues_character(text[at])) --at;
    return at;
}

// Where the line of `text` that holds `at` starts and ends (before its
// line break)
TextRange line_span(string_view text, std::size_t at) {
    std::size_t before = at == 0 ? npos : text.rfind('\n', at - 1);
    return {before == npos ? 0 : before + 1, line_end(text, at)};
}

// Whether the `=` at `at` is in a comparison (`==`, `<=`, `>=`, `!=`), and
// so is not the `=` of a `key=value`. In a value it is an operator of a
// condition without quotes (`m=2==1k?1:2`). In the place of a key the
// parser reads no key there either: the `<`, `>` or `!` before the `=` is
// a character of the name, and `r==1k` has no value after its `=`.
bool in_comparison(string_view text, std::size_t at) {
    bool second = at > 0 && string_view("<>!=").find(text[at - 1]) != npos;
    bool first_of_two = at + 1 < text.size() && text[at + 1] == '=';
    return second || first_of_two;
}

} // namespace

// -------------------------------------------------- a value on one line

std::string one_line(string_view text, bool quoted) {
    if (text.find_first_of("\n$") == npos) return std::string(text);
    std::string out;
    out.reserve(text.size());
    bool inside = quoted;
    std::size_t depth = 0; // open parentheses outside quotes
    char separator = ' ';  // before the next line: a line break after a kept line
    bool first = true;
    for (bool more = true; more; first = false) {
        string_view line = trim_end(trim_start(split_at(text, '\n', more)));
        if (!first) {
            bool plus = starts_with(line, '+');
            if (!plus && (inside || (depth > 0 && starts_with(line, '*')))) {
                out += '\n';
                out += line;
                separator = '\n';
                continue;
            }
            if (starts_with(line, '*')) continue;
            if (plus) line.remove_prefix(1);
            line = trim_start(line);
        }
        std::size_t end = line.size();
        for (std::size_t k = 0; k < line.size(); ++k) {
            char c = line[k];
            if (c == '\'') {
                inside = !inside;
            } else if (inside) {
                continue;
            } else if (c == '(') {
                ++depth;
            } else if (c == ')') {
                if (depth > 0) --depth;
            } else if (c == '$') {
                end = k;
                break;
            }
        }
        line = trim_end(line.substr(0, end));
        if (line.empty()) continue;
        if (!out.empty()) out += separator;
        separator = ' ';
        out += line;
    }
    return out;
}

QuoteFault quote_fault(string_view line) {
    if (line.find('\n') != npos) return QuoteFault::CommentLine;
    if (line.find('$') != npos) return QuoteFault::Dollar;
    return QuoteFault::None;
}

QuoteFault raw_quote_fault(string_view text, bool quoted) {
    bool inside = quoted;
    std::size_t depth = 0;
    bool dollar = false;
    bool first = true;
    for (bool more = true; more; first = false) {
        string_view line = trim_start(split_at(text, '\n', more));
        if (!first && !starts_with(line, '+')) {
            if (inside) return QuoteFault::CommentLine;
            if (starts_with(line, '*')) {
                if (depth > 0) return QuoteFault::ParenCommentLine;
                continue;
            }
        }
        for (char c : line) {
            if (c == '\'') {
                inside = !inside;
            } else if (c == '$') {
                if (!inside) break;
                dollar = true;
            } else if (inside) {
                continue;
            } else if (c == '(') {
                ++depth;
            } else if (c == ')') {
                if (depth > 0) --depth;
            }
        }
    }
    return dollar ? QuoteFault::Dollar : QuoteFault::None;
}

bool has_braces(string_view text, std::size_t start) {
    TextRange rest = statement_rest(text, start);
    string_view lines = text.substr(rest.start, rest.end - rest.start);
    for (bool more = true; more;) {
        string_view code = trim_start(split_at(lines, '\n', more));
        if (starts_with(code, '*')) continue;
        if (code.substr(0, code.find('$')).find_first_of("{}") != npos) return true;
    }
    return false;
}

// -------------------------------------------- the line of a place, to show

std::size_t characters_end(string_view text, std::size_t count) {
    std::size_t characters = 0;
    for (std::size_t at = 0; at < text.size(); ++at) {
        if (continues_character(text[at])) continue;
        if (characters == count) return at;
        ++characters;
    }
    return text.size();
}

std::string shorten(string_view text) {
    std::size_t end = characters_end(text, kQuoteMax);
    return end == text.size() ? std::string(text) : std::string(text.substr(0, end)) + "...";
}

std::string line_at(string_view text, std::size_t at) {
    TextRange line = line_span(text, character_start(text, at));
    return shorten(trim_end(trim_start(text.substr(line.start, line.end - line.start))));
}

const std::string& LineMemo::line_at(std::size_t file, string_view text, std::size_t at) {
    at = character_start(text, at);
    bool known = has_line_ && file_ == file && span_.start <= at && at <= span_.end;
    if (!known) {
        has_line_ = true;
        file_ = file;
        span_ = line_span(text, at);
        line_ = shorten(trim_end(trim_start(text.substr(span_.start, span_.end - span_.start))));
    }
    return line_;
}

// ------------------------------------------------------------- numbers

bool whole_number(string_view text, double& value) {
    ScannedNumber number;
    if (!scan_number(text, number) || number.len != text.size()) return false;
    value = number.value;
    return true;
}

bool read_count(string_view text, std::size_t& count) {
    if (!text.empty() && text[0] == '+') text.remove_prefix(1);
    if (text.empty()) return false;
    std::size_t value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return false;
        const std::size_t digit = static_cast<std::size_t>(c - '0');
        if (value > (SIZE_MAX - digit) / 10) return false;
        value = value * 10 + digit;
    }
    count = value;
    return true;
}

// -------------------------------------------------- the tokens of a line

bool next_token(string_view text, std::size_t at, std::size_t& start) {
    // after a line end: a `+` goes on with the statement
    bool line_start = false;
    for (;;) {
        while (at < text.size() && (is_blank(text[at]) || text[at] == '\r')) ++at;
        if (at >= text.size()) return false;
        char c = text[at];
        if (c == '\n') {
            ++at;
            line_start = true;
        } else if (c == '+' && line_start) {
            ++at;
            line_start = false;
        } else if (c == '$' || (c == '*' && line_start)) {
            at = line_end(text, at);
        } else if (line_start) {
            return false;
        } else {
            start = at;
            return true;
        }
    }
}

bool token_at(string_view text, std::size_t from, TextRange& token) {
    if (!next_token(text, from, token.start)) return false;
    token.end = token.start;
    while (token.end < text.size() && !is_ascii_space(text[token.end]) && text[token.end] != '$') {
        ++token.end;
    }
    return true;
}

bool number_token(string_view text, std::size_t from, double value, TextRange& token) {
    TextRange found;
    if (!token_at(text, from, found)) return false;
    ScannedNumber number;
    std::size_t size = found.end - found.start;
    if (!scan_number(text.substr(found.start, size), number)) return false;
    if (number.len != size || number.value != value) return false;
    token = found;
    return true;
}

bool positional_token(string_view text, std::size_t at, TextRange& token) {
    std::size_t start = 0;
    if (!next_token(text, at, start)) return false;
    std::size_t end = start;
    if (text[start] == '\'') {
        std::size_t close = text.find('\'', start + 1);
        end = close == npos ? text.size() : close + 1;
    } else {
        while (end < text.size() && !is_ascii_space(text[end]) && text[end] != '$' &&
               text[end] != '=') {
            ++end;
        }
    }
    // a `key=` word: the keywords start here
    std::size_t next = 0;
    bool key = (end < text.size() && text[end] == '=') ||
               (next_token(text, end, next) && text[next] == '=');
    if (end == start || key) return false;
    token = {start, end};
    return true;
}

std::vector<string_view> positional_words(string_view text, std::size_t at, std::size_t max) {
    std::vector<string_view> words;
    TextRange token;
    while (words.size() < max && positional_token(text, at, token)) {
        words.push_back(text.substr(token.start, token.end - token.start));
        at = token.end;
    }
    return words;
}

std::vector<string_view> argument_words(string_view arguments) {
    std::vector<string_view> words;
    bool in_word = false;
    std::size_t start = 0;
    std::size_t depth = 0;
    auto begin_word = [&](std::size_t at) {
        if (!in_word) start = at;
        in_word = true;
    };
    for (std::size_t k = 0; k < arguments.size(); ++k) {
        char c = arguments[k];
        if (c == '\'') {
            begin_word(k);
            std::size_t close = arguments.find('\'', k + 1);
            k = close == npos ? arguments.size() : close;
        } else if (c == '(') {
            begin_word(k);
            ++depth;
        } else if (c == ')') {
            if (depth > 0) --depth;
        } else if (depth == 0 && (is_blank(c) || c == '\r' || c == ',')) {
            if (in_word) words.push_back(arguments.substr(start, k - start));
            in_word = false;
        } else {
            begin_word(k);
        }
    }
    if (in_word) words.push_back(arguments.substr(start));
    return words;
}

std::vector<string_view> pwl_values(string_view arguments) {
    std::vector<string_view> words = argument_words(arguments);
    auto ends_values = [](string_view word) {
        return equals_ignore_case(word, "r") ||
               (!starts_with(word, '\'') && word.find('=') != npos);
    };
    words.erase(std::find_if(words.begin(), words.end(), ends_values), words.end());
    return words;
}

// ------------------------------------------------ the `key=value` words

TextRange statement_rest(string_view text, std::size_t from) {
    std::size_t start = skip_blanks(text, from);
    std::size_t end = line_end(text, start);
    std::size_t next = end;
    while (next < text.size()) {
        std::size_t line = skip_blanks(text, next + 1);
        char c = line < text.size() ? text[line] : '\0';
        if (c == '+') {
            end = line_end(text, line);
            next = end;
        } else if (c == '*' || c == '$' || c == '\n' || c == '\r') {
            next = line_end(text, line);
        } else {
            break;
        }
    }
    while (end > start && is_ascii_space(text[end - 1])) --end;
    return {start, end};
}

bool value_start(string_view text, std::size_t key_end, std::size_t& value_start) {
    std::size_t at = skip_blanks(text, key_end);
    if (at >= text.size() || text[at] != '=') return false;
    value_start = at + 1;
    return true;
}

bool keywords(string_view text, std::size_t from, string_view key, Keywords& found) {
    TextRange rest = statement_rest(text, from);
    string_view statement = text.substr(0, rest.end);
    std::size_t start = rest.start;
    bool has_key = false;
    // after a line end: a `*` line is a comment
    bool line_start = false;
    for (std::size_t at = start; at < statement.size();) {
        char c = statement[at];
        if (line_start && !is_blank(c) && c != '\r') {
            line_start = false;
            if (c == '*') {
                at = line_end(statement, at);
                continue;
            }
        }
        if (c == '\n') {
            line_start = true;
            ++at;
        } else if (c == '$' && (at == start || is_ascii_space(statement[at - 1]))) {
            at = line_end(statement, at);
        } else if (c == '\'' || c == '{') {
            std::size_t close = statement.find(c == '{' ? '}' : '\'', at + 1);
            at = close == npos ? statement.size() : close + 1;
        } else if (c == '=' && !in_comparison(statement, at)) {
            // the word before the `=`
            std::size_t word_end = at;
            while (word_end > start && is_blank(statement[word_end - 1])) --word_end;
            std::size_t word_start = word_end;
            while (word_start > start && !is_ascii_space(statement[word_start - 1]) &&
                   statement[word_start - 1] != '+' && statement[word_start - 1] != '=') {
                --word_start;
            }
            if (equals_ignore_case(statement.substr(word_start, word_end - word_start), key)) {
                if (!has_key) found.first_key = {word_start, word_end};
                has_key = true;
                found.last_value = at + 1;
            }
            ++at;
        } else {
            ++at;
        }
    }
    return has_key;
}

string_view keyword_before(string_view text, std::size_t at, string_view key, bool need_equals) {
    std::size_t end = std::min(at, text.size());
    if (end > 0 && text[end - 1] == '\'') --end;
    std::size_t before = before_blanks(text, end);
    if (before > 0 && text[before - 1] == '=') {
        end = before_blanks(text, before - 1);
    } else if (!need_equals && before < end) {
        end = before;
    } else {
        return {};
    }
    if (end < key.size()) return {};
    std::size_t start = end - key.size();
    string_view word = text.substr(start, key.size());
    bool bounded = start == 0 || string_view(" \t\n\r+").find(text[start - 1]) != npos;
    return bounded && equals_ignore_case(word, key) ? word : string_view();
}

bool after_eq(string_view text, std::size_t start) {
    std::size_t at = before_blanks(text, std::min(start, text.size()));
    if (at > 0 && text[at - 1] == '\'') at = before_blanks(text, at - 1);
    if (at > 0 && text[at - 1] == '=') return true;
    // the `+` that starts the line of the value
    if (at == 0 || text[at - 1] != '+') return false;
    std::size_t line_start = before_blanks(text, at - 1);
    // Up the lines before it: the last one that is not blank, not a
    // comment line and not a `+` line with only a comment ends with `=`.
    while (line_start > 0 && text[line_start - 1] == '\n') {
        std::size_t end = line_start - 1;
        line_start = line_span(text, end).start;
        string_view line = text.substr(line_start, end - line_start);
        std::size_t code = skip_blanks(line, 0);
        if (code == line.size() || line[code] == '*') continue;
        // up to a `$` comment
        bool inside = false;
        std::size_t cut = 0;
        for (; cut < line.size(); ++cut) {
            if (line[cut] == '\'') inside = !inside;
            if (line[cut] == '$' && !inside) break;
        }
        line = line.substr(0, cut);
        while (!line.empty() && is_ascii_space(line.back())) line.remove_suffix(1);
        while (!line.empty() && is_ascii_space(line.front())) line.remove_prefix(1);
        if (line.empty() || line == "+") continue;
        return line.back() == '=';
    }
    return false;
}

} // namespace spice::query
