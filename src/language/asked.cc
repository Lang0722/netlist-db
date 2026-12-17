// What a place asks for: the site of the tables that holds it, else the rules
// of the line around it.
#include "language/asked.h"

#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <string>
#include <string_view>

#include "command_names.h"
#include "editor/places.h"
#include "text/chars.h"

namespace spice::language {

namespace {

using std::string_view;

// A byte of the name of a node, a subckt or a model
bool in_wide_name(char c) {
    return in_plain_name(c) || string_view("!#%[]<>/.:~$").find(c) != string_view::npos;
}

// The word of `text` at byte `offset`, made of the bytes of `part`
bool word_at(string_view text, std::size_t offset, bool (*part)(char), Span& word) {
    if (offset > text.size()) return false;
    std::size_t start = offset;
    while (start > 0 && part(text[start - 1])) --start;
    std::size_t end = offset;
    while (end < text.size() && part(text[end])) ++end;
    if (start == end) return false;
    word = span_at(start, end - start);
    return true;
}

// Whether the word at byte `at` of `line` stands in an expression: inside
// quotes, or right after an operator or a `=`
bool in_expression(string_view line, std::size_t at) {
    string_view before = trim_start(line.substr(0, at));
    // (the `+` that starts a continuation line is no operator)
    if (!before.empty() && before.front() == '+') before.remove_prefix(1);
    std::size_t quotes = static_cast<std::size_t>(
        std::count_if(before.begin(), before.end(), [](char c) { return c == '\'' || c == '"'; }));
    if (quotes % 2 == 1) return true;
    before = trim_end(before);
    string_view operators = "=(,*+-/?:<>&|!";
    return !before.empty() && operators.find(before.back()) != string_view::npos;
}

// The output variables of HSPICE whose argument is a node or an element:
// `v(out)`, `i(r1)`, and their parts (`vm`, `vdb`, `i1`, ...)
bool is_output_variable(string_view name) {
    static constexpr string_view kNames[] = {"v",  "vm", "vr", "vi", "vp", "vdb", "vt", "i",  "im",
                                             "ir", "ii", "ip", "idb", "i1", "i2", "i3", "i4"};
    for (string_view known : kNames) {
        if (equals_ignore_case(name, known)) return true;
    }
    return false;
}

// Whether the word at byte `at` of `line` is the argument of an output
// variable (`a` of `v(a)`, also in an expression): a node, not a parameter
bool in_output_variable(string_view line, std::size_t at) {
    std::size_t closed = 0;
    std::size_t open = at;
    while (open > 0) {
        char c = line[--open];
        if (c == ')') {
            ++closed;
        } else if (c == '(' && closed > 0) {
            --closed;
        } else if (c == '(') {
            std::size_t start = open;
            while (start > 0 && std::isalnum(static_cast<unsigned char>(line[start - 1])) != 0) {
                --start;
            }
            return is_output_variable(line.substr(start, open - start));
        }
    }
    return false;
}

// Where the `$` comment of `line` starts; its length when it has none. A `$`
// in quotes, and in a word that starts with a letter, is no comment (the rule
// of the parser: `has_dollar_comment`).
std::size_t comment_start(string_view line) {
    bool in_quote = false;
    bool in_word = false;
    bool word_is_name = false;
    for (std::size_t at = 0; at < line.size(); ++at) {
        char c = line[at];
        if (c == '\'') in_quote = !in_quote;
        if (c == '$' && !in_quote && !(in_word && word_is_name)) return at;
        bool part = in_plain_name(c) || c == '.' || c == '$';
        if (part && !in_word) {
            auto byte = static_cast<unsigned char>(c);
            word_is_name = std::isalpha(byte) != 0 || c == '_' || byte >= 0x80;
        }
        in_word = part;
    }
    return line.size();
}

// The line of `text` that holds byte `offset`: its start and its end, before
// its line break
void line_around(string_view text, std::size_t offset, std::size_t& start, std::size_t& end) {
    std::size_t at = std::min(offset, text.size());
    start = at == 0 ? 0 : text.rfind('\n', at - 1);
    start = start == string_view::npos || at == 0 ? 0 : start + 1;
    end = text.find('\n', at);
    if (end == string_view::npos) end = text.size();
}

// The dot command of the statement of the line at `line_start` (in lower
// case, by its full name; empty for an element line), and where its word
// ends when it is on that line (else 0). A `+` line is of the statement of
// the line it continues; the blank and comment lines between are passed over.
std::string command_of_line(string_view text, std::size_t line_start, std::size_t& word_end) {
    auto line_at = [&](std::size_t start) {
        std::size_t end = text.find('\n', start);
        return text.substr(start, (end == string_view::npos ? text.size() : end) - start);
    };
    auto continues = [](string_view line) {
        line = trim_start(line);
        return line.empty() || line.front() == '+' || line.front() == '*' || line.front() == '$';
    };
    std::size_t start = line_start;
    while (start > 0 && continues(line_at(start))) {
        // (the line break at `start - 1` ends the line before)
        std::size_t before = start >= 2 ? text.rfind('\n', start - 2) : string_view::npos;
        start = before == string_view::npos ? 0 : before + 1;
    }
    string_view line = line_at(start);
    std::size_t lead = line.size() - trim_start(line).size();
    word_end = 0;
    if (lead >= line.size() || line[lead] != '.') return {};
    string_view word = line.substr(lead + 1);
    std::size_t length = 0;
    while (length < word.size() && std::isalnum(static_cast<unsigned char>(word[length])) != 0) {
        ++length;
    }
    if (start == line_start) word_end = start + lead + 1 + length;
    std::string lower = ascii_lower(word.substr(0, length));
    return std::string(canonical_command(lower));
}

// What the words of a statement are, when the parser keeps no site for them
enum class Words {
    Nodes,          // `.global vdd`, `.connect a b`
    NodesAndValues, // `.ic out=0.9`, `.nodeset v(a)='vdd/2'`
    Subckt,         // `.ends inv`
    Outputs,        // `.print`: only an expression names something (`par('a*2')`)
    Values,         // `.dc vdd 0 1.8 0.1`, `.temp t`, `.option scale=s`
    Nothing,        // `.title`, `.end`
    Any,            // an element line
};

Words words_of(const std::string& command) {
    if (command.empty()) return Words::Any;
    auto is = [&](std::initializer_list<string_view> names) {
        return std::find(names.begin(), names.end(), command) != names.end();
    };
    if (is({"global", "connect"})) return Words::Nodes;
    if (is({"ic", "nodeset", "dcvolt"})) return Words::NodesAndValues;
    if (is({"ends", "eom"})) return Words::Subckt;
    if (is({"print", "probe", "plot", "graph", "meas", "measure"})) return Words::Outputs;
    if (is({"title", "end", "endl", "alter", "protect", "unprot", "hdl", "vec"})) {
        return Words::Nothing;
    }
    return Words::Values;
}

// The site of `file` that holds byte `offset`
const editor::Site* site_at(const editor::File& file, std::size_t offset) {
    auto after = std::upper_bound(
        file.sites.begin(), file.sites.end(), offset,
        [](std::size_t at, const editor::Site& site) { return at < site.start; });
    if (after == file.sites.begin()) return nullptr;
    const editor::Site& site = *(after - 1);
    return offset <= std::size_t{site.start} + site.len ? &site : nullptr;
}

// What the site `site` of `file` asks for
bool asked_by_site(Reader& reader, std::uint32_t file, std::size_t offset, const editor::Site& site,
                   Asked& asked) {
    const editor::Document& document = reader.document();
    string_view text = document.files[file].text;
    string_view line = text;
    std::size_t line_start = 0;
    std::size_t line_end = 0;
    line_around(text, offset, line_start, line_end);
    line = text.substr(line_start, line_end - line_start);
    asked.word = span_at(site.start, site.len);
    asked.level = site.level;
    auto statement = [&] { return document.files[file].statements[site.of]; };
    auto with_line = [&] {
        editor::SiteLine shared = statement();
        asked.element = span_at(shared.element_start, shared.element_len);
        asked.callee = span_at(shared.callee_start, shared.callee_len);
    };
    // The argument of an output variable is a node
    auto probed = [&] {
        Span word;
        if (!word_at(text, offset, in_wide_name, word)) return false;
        if (!in_output_variable(line, word.start - line_start)) return false;
        asked.kind = Asked::Kind::Node;
        asked.word = word;
        return true;
    };
    switch (site.kind()) {
    case editor::SiteKind::Callee: asked.kind = Asked::Kind::Callee; with_line(); return true;
    case editor::SiteKind::Pin:
        asked.kind = Asked::Kind::Pin;
        asked.pin = site.pin();
        with_line();
        return true;
    case editor::SiteKind::Model: asked.kind = Asked::Kind::Model; return true;
    case editor::SiteKind::Element:
        asked.kind = Asked::Kind::Element;
        asked.element = asked.word;
        return true;
    case editor::SiteKind::Node: asked.kind = Asked::Kind::Node; return true;
    case editor::SiteKind::Key:
        with_line();
        // (a parameter of the element itself has no definition)
        asked.kind = asked.callee.len > 0 ? Asked::Kind::CalleeParam : Asked::Kind::Element;
        return true;
    case editor::SiteKind::CardKey: return false;
    case editor::SiteKind::Function: {
        Span word;
        if (!word_at(text, offset, in_plain_name, word)) return false;
        asked.word = word;
        string_view name = text.substr(word.start, word.len);
        for (std::uint32_t k = document.functions[site.of]; k < document.functions[site.of + 1];
             ++k) {
            Span argument = span_at(document.arguments[k].start, document.arguments[k].len);
            if (equals_ignore_case(text.substr(argument.start, argument.len), name)) {
                asked.kind = Asked::Kind::Argument;
                asked.argument = argument;
                return true;
            }
        }
        asked.kind = Asked::Kind::Value;
        return true;
    }
    case editor::SiteKind::ModelOrValue:
    case editor::SiteKind::Expr: {
        if (probed()) return true;
        Span word;
        // (a model name may hold what the name of a parameter does not: `rmod.1`)
        bool whole = site.kind() == editor::SiteKind::ModelOrValue &&
                     word_at(text, offset, in_wide_name, word) && word.start == site.start &&
                     word.len == site.len;
        if (whole) {
            asked.kind = Asked::Kind::ModelOrValue;
            return true;
        }
        if (!word_at(text, offset, in_plain_name, word)) return false;
        asked.kind = Asked::Kind::Value;
        asked.word = word;
        return true;
    }
    }
    return false;
}

} // namespace

bool in_plain_name(char c) {
    auto byte = static_cast<unsigned char>(c);
    return byte >= 0x80 || std::isalnum(byte) != 0 || c == '_';
}

bool asked_at(Reader& reader, std::uint32_t file, std::size_t offset, Asked& asked) {
    const editor::Document& document = reader.document();
    const editor::File& f = document.files[file];
    string_view text = f.text;
    asked = Asked();
    asked.file = file;
    if (offset > text.size()) return false;
    if (const editor::Site* site = site_at(f, offset)) {
        return asked_by_site(reader, file, offset, *site, asked);
    }
    // No part of the parse holds the place: the word is read by the line.
    std::size_t line_start = 0;
    std::size_t line_end = 0;
    line_around(text, offset, line_start, line_end);
    string_view line = text.substr(line_start, line_end - line_start);
    bool in_title = f.has_title && offset >= f.title.start && offset <= f.title.start + f.title.len;
    string_view words = trim_start(line);
    if ((!words.empty() && words.front() == '*') || offset - line_start >= comment_start(line) ||
        in_title) {
        return false;
    }
    asked.level = reader.level_at(file, offset);
    std::uint32_t def = reader.def_at(file, offset);
    if (def != editor::kNone) {
        asked.kind = Asked::Kind::Definition;
        asked.target = def;
        asked.word = span_at(document.defs[def].name.start, document.defs[def].name.len);
        return true;
    }
    std::uint32_t written_line = editor::place_of(f, offset).line + 1;
    for (const editor::IncludeLine& include : f.includes) {
        if (include.line != written_line) continue;
        asked.kind = Asked::Kind::Include;
        asked.target = include.target;
        return true;
    }
    Span word;
    if (!word_at(text, offset, in_wide_name, word)) return false;
    asked.word = word;
    std::size_t at = word.start - line_start;
    if (in_output_variable(line, at)) {
        asked.kind = Asked::Kind::Node;
        return true;
    }
    std::size_t command_end = 0;
    std::string command = command_of_line(text, line_start, command_end);
    if (word.start < command_end) return false;
    // A name of an expression: a parameter or a function
    auto in_value = [&] {
        Span plain;
        if (!word_at(text, offset, in_plain_name, plain)) return false;
        asked.kind = Asked::Kind::Value;
        asked.word = plain;
        return true;
    };
    switch (words_of(command)) {
    case Words::Nodes: asked.kind = Asked::Kind::Node; return true;
    case Words::NodesAndValues: {
        string_view after = trim_start(line.substr(word.start + word.len - line_start));
        bool is_key = !after.empty() && after.front() == '=';
        if (!is_key && in_expression(line, at)) return in_value();
        asked.kind = Asked::Kind::Node;
        return true;
    }
    case Words::Subckt: asked.kind = Asked::Kind::Subckt; return true;
    case Words::Outputs: return in_expression(line, at) && in_value();
    case Words::Values: return in_value();
    case Words::Nothing: return false;
    case Words::Any:
        // an element line that the parser did not read
        if (in_expression(line, at)) return in_value();
        asked.kind = Asked::Kind::Any;
        return true;
    }
    return false;
}

} // namespace spice::language
