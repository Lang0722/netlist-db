#include "query/dspf/format/syntax.h"

#include "query/text.h"
#include "text/chars.h"

namespace spice::query::dspf {

namespace {

using std::string_view;

// Whether `text` holds `words` (lower case), in any letter case
bool holds_ignore_case(string_view text, string_view words) {
    for (std::size_t at = 0; at + words.size() <= text.size(); ++at) {
        if (equals_ignore_case(text.substr(at, words.size()), words)) return true;
    }
    return false;
}

// Whether the ASCII byte `c` is white space
bool is_ascii_space(unsigned char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

// Whether the byte `c` is an ASCII character after the space: a letter, a
// digit or a mark
bool is_plain_ascii(unsigned char c) { return c > ' ' && c < 0x80; }

// The length of the white space character at `at` in `text`, else 0
std::size_t space_len(string_view text, std::size_t at) {
    const unsigned char c = static_cast<unsigned char>(text[at]);
    if (c < 0x80) return is_ascii_space(c) ? 1 : 0;
    const Char ch = first_char(text.substr(at));
    return is_whitespace(ch.code) ? ch.len : 0;
}

// The length of the character at `at` in `text`
std::size_t char_len(string_view text, std::size_t at) {
    return static_cast<unsigned char>(text[at]) < 0x80 ? 1 : first_char(text.substr(at)).len;
}

// Sets `field` to the next field of a record, and moves `text` after it:
// the fields are split at white space and `)`.
bool next_field(string_view& text, string_view& field) {
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t space = text[at] == ')' ? 1 : space_len(text, at);
        if (space == 0) break;
        at += space;
    }
    std::size_t end = at;
    while (end < text.size() && text[end] != ')' && space_len(text, end) == 0) {
        end += char_len(text, end);
    }
    field = text.substr(at, end - at);
    text.remove_prefix(end);
    return !field.empty();
}

// The fields of a `*|P`, `*|I` or `*|S` record: the text after its
// keyword, without the white space and the `(` at its start
string_view record_fields(string_view rest) {
    rest = trim_start(rest);
    while (!rest.empty() && rest.front() == '(') rest.remove_prefix(1);
    return rest;
}

// The text before an inline `$` comment (a `$` at the start or after a
// space)
string_view before_comment(string_view line) {
    auto is_space_before = [](char c) {
        return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r';
    };
    for (std::size_t at = line.find('$'); at != string_view::npos; at = line.find('$', at + 1)) {
        if (at == 0 || is_space_before(line[at - 1])) return line.substr(0, at);
    }
    return line;
}

} // namespace

bool next_word(string_view& text, string_view& word) {
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t space = space_len(text, at);
        if (space == 0) break;
        at += space;
    }
    std::size_t end = at;
    while (end < text.size()) {
        // (most characters of a word are plain ASCII, which is never white space)
        if (is_plain_ascii(static_cast<unsigned char>(text[end]))) {
            ++end;
        } else if (space_len(text, end) == 0) {
            end += char_len(text, end);
        } else {
            break;
        }
    }
    word = text.substr(at, end - at);
    text.remove_prefix(end);
    return !word.empty();
}

Kind kind_of(string_view body) {
    Kind kind;
    const string_view line = trim_start(body);
    if (line.empty()) return kind;
    kind.text = line;
    if (starts_with(line, "*|")) {
        kind.type = Kind::Type::Record;
        kind.text = line.substr(2);
    } else if (line[0] == '*') {
        // StarRC and Calibre write `* Instance Section` before the device
        // lines, which can start with R or C
        kind.type = Kind::Type::Comment;
        kind.section = holds_ignore_case(line, "instance section");
    } else if (line[0] == '+') {
        kind.type = Kind::Type::Plus;
    } else if (line[0] == '$') {
        kind.type = Kind::Type::Dollar;
    } else if (line[0] == '.') {
        kind.type = Kind::Type::Dot;
        string_view rest = line;
        next_word(rest, kind.word);
    } else {
        kind.type = Kind::Type::Element;
        kind.letter = ascii_lower(line[0]);
    }
    return kind;
}

Record record_of(string_view text) {
    Record record;
    std::size_t end = 0;
    while (end < text.size() && text[end] != '(' && space_len(text, end) == 0) {
        end += char_len(text, end);
    }
    const string_view keyword = text.substr(0, end);
    string_view rest = text.substr(end);
    // (a header record with no character sets the default one)
    auto header_char = [&](Record::Type type, string_view standard) {
        record.type = type;
        const string_view value = trim_start(rest);
        record.character = value.empty() ? standard : value.substr(0, char_len(value, 0));
    };
    auto node = [&](NodeRecord kind) {
        record.type = Record::Type::Node;
        record.node = kind;
        record.rest = rest;
    };
    if (equals_ignore_case(keyword, "net")) {
        string_view cap;
        if (!next_word(rest, record.name)) return record;
        record.type = Record::Type::Net;
        record.has_total_cap = next_word(rest, cap) && plain_number(cap, record.total_cap);
    } else if (equals_ignore_case(keyword, "divider")) {
        header_char(Record::Type::Divider, "/");
    } else if (equals_ignore_case(keyword, "delimiter")) {
        header_char(Record::Type::Delimiter, ":");
    } else if (equals_ignore_case(keyword, "p")) {
        node(NodeRecord::P);
    } else if (equals_ignore_case(keyword, "i")) {
        node(NodeRecord::I);
    } else if (equals_ignore_case(keyword, "s")) {
        node(NodeRecord::S);
    }
    return record;
}

bool record_node(string_view rest, string_view& node) {
    string_view fields = record_fields(rest);
    return next_field(fields, node);
}

bool inst_pin(string_view rest, string_view delimiter, string_view& instance, string_view& pin) {
    string_view fields = record_fields(rest);
    string_view first;
    if (!next_field(fields, first)) return false;
    if (!next_field(fields, instance) || !next_field(fields, pin)) {
        const std::size_t at = first.rfind(delimiter);
        if (at == string_view::npos) return false;
        instance = first.substr(0, at);
        pin = first.substr(at + delimiter.size());
    }
    return !instance.empty() && !pin.empty();
}

bool ports_in(string_view text, std::vector<std::string>& ports) {
    string_view word;
    while (next_word(text, word)) {
        if (word.find('=') != string_view::npos) return false;
        ports.emplace_back(word);
    }
    return true;
}

bool is_subckt(string_view word) {
    return equals_ignore_case(word, ".subckt") || equals_ignore_case(word, ".macro");
}

bool is_ends(string_view word) {
    return equals_ignore_case(word, ".ends") || equals_ignore_case(word, ".eom");
}

std::vector<string_view> rc_words(string_view line) {
    std::vector<string_view> words;
    string_view rest = before_comment(line);
    string_view word;
    while (next_word(rest, word)) words.push_back(word);
    return words;
}

bool read_rc_words(string_view line, RcWords& words) {
    words.rest = before_comment(line);
    return next_word(words.rest, words.name) && next_word(words.rest, words.nodes[0]) &&
           next_word(words.rest, words.nodes[1]);
}

bool rc_value(const RcWords& words, RcLetter letter, double& value) {
    const char key = letter == RcLetter::R ? 'r' : 'c';
    string_view rest = words.rest;
    string_view word;
    string_view bare;
    while (next_word(rest, word)) {
        const std::size_t eq = word.find('=');
        if (eq == string_view::npos) {
            if (bare.empty()) bare = word;
        } else if (eq == 1 && ascii_lower(word[0]) == key) {
            return plain_number(word.substr(2), value);
        }
    }
    return !bare.empty() && plain_number(bare, value);
}

bool plain_number(string_view word, double& value) {
    auto is_quote = [](char c) { return c == '\'' || c == '"'; };
    while (!word.empty() && is_quote(word.front())) word.remove_prefix(1);
    while (!word.empty() && is_quote(word.back())) word.remove_suffix(1);
    return whole_number(word, value);
}

} // namespace spice::query::dspf
