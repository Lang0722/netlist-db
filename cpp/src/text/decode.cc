#include "text/decode.h"

#include <cstring>

#include "command_names.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// ------------------------------------------------------------- UTF-8

// The length of the UTF-8 character at the start of `s`, or 0 when no
// well-formed character starts there (the rules of the Unicode standard:
// no overlong form, no surrogate, nothing above U+10FFFF).
std::size_t utf8_char_len(string_view s) {
    auto byte = [&](std::size_t k) { return static_cast<unsigned char>(s[k]); };
    auto continues = [&](std::size_t k, unsigned char low, unsigned char high) {
        return k < s.size() && byte(k) >= low && byte(k) <= high;
    };
    unsigned char b0 = byte(0);
    if (b0 < 0x80) return 1;
    if (b0 >= 0xC2 && b0 <= 0xDF) return continues(1, 0x80, 0xBF) ? 2 : 0;
    if (b0 >= 0xE0 && b0 <= 0xEF) {
        unsigned char low = b0 == 0xE0 ? 0xA0 : 0x80;
        unsigned char high = b0 == 0xED ? 0x9F : 0xBF;
        return continues(1, low, high) && continues(2, 0x80, 0xBF) ? 3 : 0;
    }
    if (b0 >= 0xF0 && b0 <= 0xF4) {
        unsigned char low = b0 == 0xF0 ? 0x90 : 0x80;
        unsigned char high = b0 == 0xF4 ? 0x8F : 0xBF;
        bool ok = continues(1, low, high) && continues(2, 0x80, 0xBF) && continues(3, 0x80, 0xBF);
        return ok ? 4 : 0;
    }
    return 0;
}

// The offset of the first byte of `s` that is not ASCII, or its length.
std::size_t ascii_prefix_len(string_view s) {
    std::size_t at = 0;
    // eight bytes at a time: a netlist is almost always ASCII
    while (at + 8 <= s.size()) {
        std::uint64_t word = 0;
        std::memcpy(&word, s.data() + at, 8);
        if (word & 0x8080808080808080ULL) break;
        at += 8;
    }
    while (at < s.size() && static_cast<unsigned char>(s[at]) < 0x80) ++at;
    return at;
}

// Appends the private character that stands for `byte`, which is not UTF-8:
// U+F700 + byte.
void push_raw_byte(std::string& out, unsigned char byte) {
    char32_t code = 0xF700 + byte;
    out.push_back(static_cast<char>(0xE0 | (code >> 12)));
    out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
}

// `bytes` as UTF-8 text. `lossy` is set when some bytes were not UTF-8.
std::string to_utf8(std::string bytes, bool& lossy) {
    lossy = false;
    string_view in = bytes;
    std::size_t at = ascii_prefix_len(in);
    // The common case: nothing to change.
    while (at < in.size()) {
        std::size_t len = utf8_char_len(in.substr(at));
        if (len == 0) break;
        at += len;
        at += ascii_prefix_len(in.substr(at));
    }
    if (at == in.size()) return bytes;

    lossy = true;
    std::string out;
    out.reserve(in.size() + 64);
    out.append(in.substr(0, at));
    while (at < in.size()) {
        std::size_t len = utf8_char_len(in.substr(at));
        if (len == 0) {
            push_raw_byte(out, static_cast<unsigned char>(in[at]));
            ++at;
        } else {
            out.append(in.substr(at, len));
            at += len;
        }
    }
    return out;
}

// `text` with every `from` replaced by `to`.
void replace_all(std::string& text, string_view from, string_view to) {
    std::size_t at = text.find(from);
    if (at == kNotFound) return;
    std::string out;
    out.reserve(text.size());
    std::size_t copied = 0;
    for (; at != kNotFound; at = text.find(from, copied)) {
        out.append(text, copied, at - copied);
        out.append(to);
        copied = at + from.size();
    }
    out.append(text, copied);
    text = std::move(out);
}

// Turns each CR that no LF follows into LF, and returns the lines that
// they end.
std::vector<std::uint32_t> lone_cr_to_lf(std::string& text) {
    std::vector<std::uint32_t> lines;
    if (text.find('\r') == kNotFound) return lines;
    std::uint32_t line = 1;
    for (std::size_t at = 0; at < text.size(); ++at) {
        if (text[at] == '\n') {
            ++line;
        } else if (text[at] == '\r' && (at + 1 == text.size() || text[at + 1] != '\n')) {
            lines.push_back(line);
            text[at] = '\n';
            ++line;
        }
    }
    return lines;
}

// ------------------------------------------------------ `//` comments

// Whether `line`, with no spaces before it, is a command with a file name:
// a `//` on it can be in a path.
bool names_a_file(string_view line) {
    if (!starts_with(line, '.')) return false;
    std::string word;
    for (char c : line.substr(1)) {
        if (!is_ascii_letter(c)) break;
        word.push_back(ascii_lower(c));
    }
    string_view cmd = canonical_command(word);
    return cmd == "include" || cmd == "lib" || cmd == "hdl" || cmd == "vec";
}

// HSPICE reads a word that starts with `//` as the start of a comment, on
// every kind of line. This turns such a `//` of `line` into `$ `: the
// length of the text stays, so the positions in it do too. Inside quotes,
// and on a line that names a file, `//` stays.
void slash_comment_of_line(char* line, std::size_t len) {
    string_view text(line, len);
    std::size_t first = 0;
    // (the ASCII white space, without the vertical tab)
    while (first < len && (text[first] == ' ' || text[first] == '\t' || text[first] == '\n' ||
                           text[first] == '\f' || text[first] == '\r')) {
        ++first;
    }
    string_view body = text.substr(first);
    if (starts_with(body, '*') || names_a_file(body)) return;

    char quote = 0; // the quote that is open, or 0
    bool word_start = true;
    for (std::size_t k = 0; k < len; ++k) {
        char c = line[k];
        if (quote != 0) {
            if (c == quote) quote = 0;
        } else if (c == '\'' || c == '"') {
            quote = c;
        } else if (c == '$' && word_start) {
            return;
        } else if (c == '/' && word_start && k + 1 < len && line[k + 1] == '/') {
            line[k] = '$';
            line[k + 1] = ' ';
            return;
        }
        word_start = quote == 0 && (c == ' ' || c == '\t' || c == ',' || c == '(' || c == ')');
    }
}

void slash_comments(std::string& text) {
    if (text.find("//") == kNotFound) return;
    std::size_t line_start = 0;
    while (line_start <= text.size()) {
        std::size_t line_end = text.find('\n', line_start);
        if (line_end == kNotFound) line_end = text.size();
        slash_comment_of_line(&text[line_start], line_end - line_start);
        line_start = line_end + 1;
    }
}

// ------------------------------------------------------- `\` line joins

// Whether `body` has a `$` comment, outside quotes and not in a name.
// `in_quote` is the quote state at its start, and after the call the state
// at the comment or at the end of the line.
bool has_dollar_comment(string_view body, bool& in_quote) {
    // Whether the word here starts with a letter: a `$` in such a word is
    // in a name. `in_word` is false between words.
    bool in_word = false;
    bool word_is_name = false;
    while (!body.empty()) {
        Char c = first_char(body);
        if (c.code == '\'') {
            in_quote = !in_quote;
        } else if (c.code == '$' && !in_quote && !(in_word && word_is_name)) {
            return true;
        }
        bool word_char = is_alphanumeric(c.code) || c.code == '_' || c.code == '.' || c.code == '$';
        if (!word_char) {
            in_word = false;
        } else if (!in_word) {
            in_word = true;
            word_is_name = is_alphabetic(c.code) || c.code == '_';
        }
        body.remove_prefix(c.len);
    }
    return false;
}

// The text of a line that a `\` (or, when `squeeze`, a `\\`) continues:
// without a `+` that also starts it (outside quotes), and after `\\`
// without the spaces at its start.
string_view continued_body(string_view body, bool squeeze, bool in_quote) {
    if (squeeze) body = trim_start(body);
    // (inside quotes a `+` at the start is an operator, and is kept)
    if (in_quote) return body;
    string_view after_spaces = trim_start(body);
    if (starts_with(after_spaces, '+')) {
        string_view rest = after_spaces.substr(1);
        body = squeeze ? trim_start(rest) : rest;
    }
    return body;
}

} // namespace

std::string join_continued_lines(std::string text) {
    if (text.find('\\') == kNotFound) return text;
    string_view in = text;
    std::string out;
    out.reserve(in.size());
    std::size_t moved_newlines = 0;
    bool continuing = false; // the line before ended with `\` or `\\`
    bool squeeze = false;    // ... with `\\`
    bool in_quote = false;   // the quote state of the statement being joined

    while (!in.empty()) {
        // One line: `body` without its line break, and the line break `eol`
        // (`\r\n`, `\n`, or none at the end of the text).
        std::size_t newline = in.find('\n');
        string_view line = in.substr(0, newline == kNotFound ? in.size() : newline + 1);
        in.remove_prefix(line.size());
        string_view body = line;
        string_view eol;
        if (!body.empty() && body.back() == '\n') {
            std::size_t eol_len = (body.size() >= 2 && body[body.size() - 2] == '\r') ? 2 : 1;
            eol = body.substr(body.size() - eol_len);
            body.remove_suffix(eol_len);
        }

        bool comment_line = !continuing && starts_with(trim_start(body), '*');
        if (continuing) {
            body = continued_body(body, squeeze, in_quote);
        } else {
            in_quote = false;
        }
        bool dollar_comment = has_dollar_comment(body, in_quote);
        string_view trimmed = trim_end(body);
        std::size_t backslashes = 0;
        if (!comment_line && !dollar_comment) {
            if (trimmed.size() >= 2 && trimmed.substr(trimmed.size() - 2) == "\\\\") {
                backslashes = 2;
            } else if (!trimmed.empty() && trimmed.back() == '\\') {
                backslashes = 1;
            }
        }

        if (backslashes == 0) {
            out.append(body);
            out.append(eol);
            out.append(moved_newlines, '\n');
            moved_newlines = 0;
            continuing = false;
        } else {
            string_view content = trimmed.substr(0, trimmed.size() - backslashes);
            if (backslashes == 2) {
                out.append(trim_end(content));
            } else {
                out.append(content);
                out.push_back(' ');
            }
            if (!eol.empty()) ++moved_newlines;
            continuing = true;
            squeeze = backslashes == 2;
        }
    }
    out.append(moved_newlines, '\n');
    return out;
}

std::size_t find_raw_byte(string_view text) {
    // U+F780 to U+F7FF are the bytes EF 9E 80 to EF 9F BF
    for (std::size_t at = text.find('\xEF'); at != kNotFound; at = text.find('\xEF', at + 1)) {
        if (at + 1 < text.size() && (text[at + 1] == '\x9E' || text[at + 1] == '\x9F')) return at;
    }
    return kNotFound;
}

std::uint32_t count_lines(string_view text) {
    std::uint32_t lines = 0;
    for (char c : text) {
        if (c == '\n') ++lines;
    }
    return lines;
}

DecodedText decode_bytes(std::string bytes) {
    DecodedText decoded;
    bool lossy = false;
    std::string text = to_utf8(std::move(bytes), lossy);
    replace_all(text, "\xEF\xBB\xBF", ""); // byte order marks
    replace_all(text, "\f", " ");
    decoded.lone_cr = lone_cr_to_lf(text);
    // (after the CR line ends are LF: the `//` comments are found line by line)
    slash_comments(text);
    if (lossy) {
        std::size_t at = find_raw_byte(text);
        decoded.first_non_utf8 =
            at == kNotFound ? 1 : 1 + count_lines(string_view(text).substr(0, at));
    }
    decoded.text = std::move(text);
    return decoded;
}

DecodedText decode_text(std::string bytes) {
    DecodedText decoded = decode_bytes(std::move(bytes));
    decoded.text = join_continued_lines(std::move(decoded.text));
    return decoded;
}

std::uint32_t count_statement_lines(string_view text) {
    std::uint32_t count = 0;
    bool in_section = false;
    while (!text.empty()) {
        std::size_t newline = text.find('\n');
        string_view line = trim_spaces_start(text.substr(0, newline));
        text.remove_prefix(newline == kNotFound ? text.size() : newline + 1);
        if (line.empty() || line.front() == '*' || line.front() == '$') continue;

        // The first three words of the line, before a `$` comment
        line = line.substr(0, line.find('$'));
        string_view words[3];
        for (string_view& word : words) {
            line = trim_start(line);
            std::size_t len = 0;
            while (len < line.size() && !is_whitespace(first_char(line.substr(len)).code)) {
                len += first_char(line.substr(len)).len;
            }
            word = line.substr(0, len);
            line.remove_prefix(len);
        }
        if (in_section) {
            in_section = !equals_ignore_case(words[0], ".endl");
        } else if (equals_ignore_case(words[0], ".lib") && !words[1].empty() && words[2].empty()) {
            // `.lib <section>`, not a `.lib <file> <section>` call
            in_section = true;
        } else {
            ++count;
        }
    }
    return count;
}

} // namespace spice
