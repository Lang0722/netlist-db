#include "text/decode.h"

#include <cstring>

#include "text/chars.h"
#include "text/command_names.h"
#include "text/encrypted.h"

namespace spice {

namespace {

using std::string_view;

// ------------------------------------------------------------- UTF-8

// The length of the UTF-8 character at the start of `s`, or 0 when it is not
// well formed (overlong, a surrogate, or above U+10FFFF)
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

std::size_t ascii_prefix_len(string_view s) {
    std::size_t at = 0;
    // Eight bytes at a time: a netlist is almost always ASCII
    while (at + 8 <= s.size()) {
        std::uint64_t word = 0;
        std::memcpy(&word, s.data() + at, 8);
        if (word & 0x8080808080808080ULL) break;
        at += 8;
    }
    while (at < s.size() && static_cast<unsigned char>(s[at]) < 0x80) ++at;
    return at;
}

// A byte that is not UTF-8 becomes U+F700 + byte
void push_raw_byte(std::string& out, unsigned char byte) {
    char32_t code = 0xF700 + byte;
    out.push_back(static_cast<char>(0xE0 | (code >> 12)));
    out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
}

// `lossy`: some bytes were not UTF-8
std::string utf8_of(std::string bytes, bool& lossy) {
    lossy = false;
    string_view in = bytes;
    std::size_t at = ascii_prefix_len(in);
    // The common case: nothing to change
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

// Turns each CR that no LF follows into LF; returns the lines they end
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

// ---------------------------------------------- `//` and `;` comments

// A command with a file name, where `//` can be in a path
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

// HSPICE reads a word that starts with `//` as a comment on every kind of
// line, except inside quotes and on a line that names a file. Such a `//`
// becomes `$ `, which keeps the positions. A word that starts with `;` is a
// comment of other simulators, and no name of HSPICE starts so: it becomes `$`.
// Whether the line has a `;` comment.
bool other_comment_of_line(char* line, std::size_t len, Quotes& quotes) {
    string_view text(line, len);
    string_view body = text.substr(after_spaces(text, 0));
    if (starts_with(body, '*')) return false;
    const bool slashes = !names_a_file(body);
    if (!starts_with(body, '+')) quotes = Quotes(); // a new statement

    bool word_start = true;
    for (std::size_t k = 0; k < len; ++k) {
        char c = line[k];
        if (quotes.hold(c)) {
            word_start = false;
            continue;
        }
        if (c == '$' && word_start) {
            return false;
        } else if (c == ';' && word_start) {
            line[k] = '$';
            return true;
        } else if (c == '/' && word_start && slashes && k + 1 < len && line[k + 1] == '/') {
            line[k] = '$';
            line[k + 1] = ' ';
            return false;
        }
        word_start = c == ' ' || c == '\t' || c == ',' || c == '(' || c == ')';
    }
    return false;
}

// Turns them into `$` comments; returns the lines with a `;` comment
std::vector<std::uint32_t> other_comments(std::string& text) {
    std::vector<std::uint32_t> lines;
    if (text.find("//") == kNotFound && text.find(';') == kNotFound) return lines;
    Quotes quotes; // of the statement
    std::size_t line_start = 0;
    for (std::uint32_t number = 1; line_start <= text.size(); ++number) {
        std::size_t line_end = text.find('\n', line_start);
        if (line_end == kNotFound) line_end = text.size();
        if (other_comment_of_line(&text[line_start], line_end - line_start, quotes)) {
            lines.push_back(number);
        }
        line_start = line_end + 1;
    }
    return lines;
}

// ------------------------------------------------------- `\` line joins

// A line that a `\` (`squeeze`: a `\\`) continues, without a leading `+`
// outside quotes, and after `\\` without its leading spaces
string_view continued_body(string_view body, bool squeeze, bool in_quote) {
    if (squeeze) body = trim_start(body);
    // Inside quotes a leading `+` is an operator
    if (in_quote) return body;
    string_view after_spaces = trim_start(body);
    if (starts_with(after_spaces, '+')) {
        string_view rest = after_spaces.substr(1);
        body = squeeze ? trim_start(rest) : rest;
    }
    return body;
}

} // namespace

std::string join_continued_lines(std::string text, TextJoins& joins) {
    if (text.find('\\') == kNotFound) return text;
    string_view in = text;
    std::string out;
    out.reserve(in.size());
    std::size_t moved_newlines = 0;
    bool continuing = false; // the line before ended with `\` or `\\`
    bool squeeze = false;    // ... with `\\`
    Quotes quotes;           // of the statement being joined

    for (std::uint32_t number = 0; !in.empty(); ++number) {
        // `eol`: `\r\n`, `\n`, or none at the end of the text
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
        const string_view written = body;

        bool comment_line = !continuing && starts_with(trim_start(body), '*');
        if (continuing) {
            body = continued_body(body, squeeze, quotes.open != 0);
        } else if (!starts_with(trim_start(body), '+')) {
            quotes = Quotes(); // a new statement
        }
        const bool has_comment = comment_line || dollar_comment(body, quotes) != kNotFound;
        string_view trimmed = trim_end(body);
        std::size_t backslashes = 0;
        if (!has_comment) {
            if (trimmed.size() >= 2 && trimmed.substr(trimmed.size() - 2) == "\\\\") {
                backslashes = 2;
            } else if (!trimmed.empty() && trimmed.back() == '\\') {
                backslashes = 1;
            }
        }

        // What the joined line takes of this line
        string_view piece = body;
        if (backslashes != 0) {
            string_view content = trimmed.substr(0, trimmed.size() - backslashes);
            piece = backslashes == 2 ? trim_end(content) : content;
        }
        if (continuing || backslashes != 0) {
            std::size_t column = static_cast<std::size_t>(piece.data() - written.data());
            joins.pieces.push_back(
                {out.size(), piece.size(), number, column, std::string(written)});
        }
        out.append(piece);
        if (backslashes == 0) {
            out.append(eol);
            out.append(moved_newlines, '\n');
            moved_newlines = 0;
        } else {
            if (backslashes == 1) out.push_back(' ');
            if (!eol.empty()) ++moved_newlines;
        }
        continuing = backslashes != 0;
        squeeze = backslashes == 2;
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

std::string to_utf8(std::string bytes) {
    bool lossy = false;
    return utf8_of(std::move(bytes), lossy);
}

bool TextJoins::Piece::operator==(const Piece& other) const {
    return joined == other.joined && len == other.len && line == other.line &&
           column == other.column && written == other.written;
}

bool DecodedText::operator==(const DecodedText& other) const {
    return is_binary == other.is_binary && first_non_utf8 == other.first_non_utf8 &&
           lone_cr == other.lone_cr && semicolon == other.semicolon &&
           joins.pieces == other.joins.pieces && text == other.text;
}

DecodedText decode_bytes(std::string bytes) {
    DecodedText decoded;
    decoded.is_binary = is_binary(bytes);
    if (decoded.is_binary) return decoded;
    bool lossy = false;
    std::string text = utf8_of(std::move(bytes), lossy);
    replace_all(text, "\xEF\xBB\xBF", ""); // byte order marks
    replace_all(text, "\f", " ");
    decoded.lone_cr = lone_cr_to_lf(text);
    // After the lone CRs are LF: these are found line by line
    blank_encrypted_lines(text);
    decoded.semicolon = other_comments(text);
    const std::size_t raw_byte = lossy ? find_raw_byte(text) : kNotFound;
    if (raw_byte != kNotFound) {
        decoded.first_non_utf8 = 1 + count_lines(string_view(text).substr(0, raw_byte));
    }
    decoded.text = std::move(text);
    return decoded;
}

DecodedText decode_text(std::string bytes) {
    DecodedText decoded = decode_bytes(std::move(bytes));
    decoded.text = join_continued_lines(std::move(decoded.text), decoded.joins);
    return decoded;
}

} // namespace spice
