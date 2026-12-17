// What an editor shows over a name: its statement, and its values.
#include "language/hover.h"

#include <cmath>
#include <filesystem>
#include <optional>
#include <system_error>

#include "editor/places.h"
#include "language/definition.h"
#include "language/values.h"
#include "query/resolve_element.h"
#include "query/resolve_param.h"
#include "text/chars.h"

namespace spice::language {

namespace {

constexpr std::string_view kLeftOut = "+ \u2026";

std::string_view trimmed_start(std::string_view line) {
    std::size_t at = line.find_first_not_of(" \t\r\n\v\f");
    return at == std::string_view::npos ? std::string_view() : line.substr(at);
}

// A `+` line: it goes on with the statement before it
bool continues(std::string_view line) { return starts_with(trimmed_start(line), '+'); }

// A line that does not end a statement and is not of it
bool passed_over(std::string_view line) {
    std::string_view text = trimmed_start(line);
    return text.empty() || text.front() == '*' || text.front() == '$';
}

// The line of `text` from byte `start` up to its line break (and the `\r`
// before it)
std::string_view line_from(std::string_view text, std::size_t start, std::size_t& next) {
    std::size_t end = text.find('\n', start);
    next = end == std::string_view::npos ? text.size() : end + 1;
    if (end == std::string_view::npos) return text.substr(start);
    std::string_view line = text.substr(start, end - start);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    return line;
}

// The last part of `path` (`deck.sp` of `/a/deck.sp`), or `path` when it has
// none
std::string file_name(std::string_view path) {
    while (path.size() > 1 && path.back() == '/') path.remove_suffix(1);
    std::size_t slash = path.rfind('/');
    std::string_view name = slash == std::string_view::npos ? path : path.substr(slash + 1);
    return name.empty() || name == ".." ? std::string(path) : std::string(name);
}

// `path` with its links followed, as the editor compares files; as it is
// when it cannot be read
std::string canonical(const std::string& path) {
    std::error_code error;
    std::filesystem::path found = std::filesystem::canonical(path, error);
    return error ? path : found.string();
}

// At most `max` characters of UTF-8 `text`
std::string_view first_chars(std::string_view text, std::size_t max) {
    std::size_t count = 0;
    for (std::size_t at = 0; at < text.size(); ++at) {
        if ((static_cast<unsigned char>(text[at]) & 0xc0) == 0x80) continue;
        if (count++ == max) return text.substr(0, at);
    }
    return text;
}

bool known(const query::Resolved& value) {
    return value.has_value && std::isfinite(value.value);
}

// A value for a reader: the number, the definition that gave it and its
// line; or why there is no number. Then the caveats.
std::string value_line(const query::Resolved& value) {
    std::string line = known(value)              ? shown(value.value)
                       : value.unresolved.empty() ? "no value"
                                                  : "no value: " + value.unresolved;
    if (!value.chain.empty()) {
        const query::ChainStep& step = value.chain.front();
        std::string_view text = first_chars(step.text, kMaxSource);
        line += " \u2014 `" + std::string(text);
        if (text.size() < step.text.size()) line += "\u2026";
        line += "`";
        if (step.has_loc) {
            line += " at " + file_name(step.loc.file) + ":" + std::to_string(step.loc.line);
        }
    }
    for (std::size_t k = 0; k < value.caveats.size() && k < kMaxCaveats; ++k) {
        line += "\n  - caveat: " + value.caveats[k];
    }
    return line;
}

// What the hover says first: what the name is, where, and its statement
std::string statement_text(const Reader& reader, const Asked& asked, const Target& found) {
    const editor::File& file = reader.document().files[found.file];
    if (asked.kind == Asked::Kind::Include) return "included file `" + canonical(file.path) + "`";
    std::string what;
    if (asked.kind == Asked::Kind::Pin) {
        what = "pin " + std::to_string(asked.pin + 1) + " of `" +
               std::string(reader.text(asked.file, asked.callee)) + "`: port `" +
               std::string(reader.text(found.file, found.name)) + "`";
    } else if (asked.kind == Asked::Kind::Argument) {
        what = "argument of the function";
    } else {
        switch (found.kind) {
        case Target::Kind::Subckt: what = "subckt"; break;
        case Target::Kind::Model: what = "model"; break;
        case Target::Kind::Param: what = "parameter"; break;
        case Target::Kind::Function: what = "parameter function"; break;
        case Target::Kind::Port: what = "port"; break;
        case Target::Kind::Argument:
        case Target::Kind::File: break;
        }
    }
    std::uint32_t line = editor::place_of(file, found.name.start).line + 1;
    return what + " (" + file_name(canonical(file.path)) + ":" + std::to_string(line) +
           ")\n\n```spice\n" + statement_at(file.text, found.name.start) + "\n```";
}

// What the values say first when they are not those of the document's own
// deck as written
std::string scope_note(const Scoped& scoped, const std::vector<Place>& places) {
    if (scoped.how == How::Written) {
        return "_No open deck instantiates `" + scoped.subckt +
               "`: these are its values as the top cell, with its defaults._\n\n";
    }
    if (scoped.deck == 0) return "";
    const std::string& root = places[scoped.deck].deck->document().files.front().path;
    return "_Evaluated in the deck `" + file_name(canonical(root)) + "`._\n\n";
}

// The values of the parameter `name` on the paths of `scoped`
std::string param_text(std::string_view name, const Scoped& scoped) {
    std::vector<std::string> lines;
    for (const std::string& path : scoped.paths) {
        query::Resolved value;
        query::QueryError error;
        lines.push_back(query::resolve_param(*scoped.session, path, name, value, error)
                            ? value_line(value)
                            : "no value: " + error.message);
    }
    std::string text = "**" + std::string(name) + "**";
    if (scoped.how == How::Instances) {
        for (std::size_t k = 0; k < lines.size(); ++k) {
            text += "\n- in `" + scoped.paths[k] + "`: " + lines[k];
        }
        if (scoped.more) text += "\n- \u2026 and in more instances";
        return text;
    }
    return lines.size() == 1 ? text + " = " + lines.front() : "";
}

// The parameters of an element, one line each, then its caveats
std::string params_text(const query::ElementParams& element) {
    std::string text;
    auto add = [&](const std::string& line) {
        if (!text.empty()) text += "\n";
        text += line;
    };
    for (std::size_t k = 0; k < element.params.size() && k < kMaxParams; ++k) {
        add("- `" + element.params[k].name + "` = " + value_line(element.params[k]));
    }
    if (element.params.size() > kMaxParams) {
        add("- \u2026 " + std::to_string(element.params.size() - kMaxParams) + " more");
    }
    // (what makes the whole answer less certain: an `m` on the path, ...)
    for (std::size_t k = 0; k < element.caveats.size() && k < kMaxCaveats; ++k) {
        add("- caveat: " + element.caveats[k]);
    }
    return text;
}

// The values of the element `name` on the paths of `scoped`
std::string element_text(std::string_view name, const Scoped& scoped) {
    bool several = scoped.how == How::Instances;
    std::string text;
    for (const std::string& path : scoped.paths) {
        if (!text.empty()) text += "\n\n";
        text += "**" + std::string(name) + "**";
        if (several) text += " in `" + path + "`";
        query::ElementParams element;
        query::QueryError error;
        if (!query::resolve_element(*scoped.session, element_path(path, name), element, error)) {
            text += ": no values: " + error.message;
            continue;
        }
        text += " \u2014 " + element.kind;
        if (!element.model.empty()) text += ", model `" + element.model + "`";
        text += "\n" + params_text(element);
        Multiplier multiplier;
        if (path_multiplier(*scoped.session, path, multiplier)) {
            std::string from;
            for (const std::string& line : multiplier.from) {
                from += (from.empty() ? "" : ", ") + line;
            }
            text += "\n- on this path `m` = " + engineering(multiplier.product) + " (" + from +
                    "): HSPICE uses that many of this element in parallel";
        }
    }
    if (several && scoped.more) text += "\n\n\u2026 and in more instances";
    return text;
}

// The values of what `asked` names, in the scopes of `scoped`
std::string values_text(const Reader& reader, const Asked& asked, const Scoped& scoped,
                        const std::vector<Place>& places) {
    std::string_view word = reader.text(asked.file, asked.word);
    if (asked.kind == Asked::Kind::Element || asked.kind == Asked::Kind::CalleeParam) {
        std::string_view element = reader.text(asked.file, asked.element);
        return scope_note(scoped, places) + element_text(element.empty() ? word : element, scoped);
    }
    return scope_note(scoped, places) + param_text(word, scoped);
}

// The hover at `at` of the document of `document`, on a line that its deck
// left out: the values of the element of a parasitic line of an included
// DSPF, when `at` is on its name, on the instance paths of the level around
// the line
Hover parasitic_hover(const Place& document, editor::TextPlace at, bool wait) {
    Hover answer;
    Reader& reader = document.deck->reader();
    for (std::uint32_t file : files_of_document(document)) {
        const editor::File& f = reader.document().files[file];
        if (f.lines == nullptr || at.line < f.base_line || at.line >= editor::end_line(f)) continue;
        std::string name;
        std::size_t column = 0;
        if (!reader.parasitic_at(file, at.line, name, column)) continue;
        if (at.column < column || at.column > column + name.size()) return answer;
        // the end of the last line of the text before it
        std::optional<std::size_t> before;
        for (std::uint32_t line = at.line; !before && line-- > f.base_line;) {
            before = editor::offset_of(f, {line, std::string::npos});
        }
        if (!before) return answer;
        ScopeAnswer scope = scope_at({Place{document.deck, file, *before}}, true, wait);
        switch (scope.result) {
        case ScopeAnswer::Result::Waits: answer.waits = scope.waits; return answer;
        case ScopeAnswer::Result::Failed: answer.text = "_No values: " + scope.why + "._"; break;
        case ScopeAnswer::Result::NoInstance: return answer;
        case ScopeAnswer::Result::Found:
            answer.text = scope_note(scope.scoped, {document}) + element_text(name, scope.scoped);
            break;
        }
        answer.found = true;
        return answer;
    }
    return answer;
}

} // namespace

std::string statement_at(std::string_view text, std::size_t offset) {
    std::size_t start = text.substr(0, offset).rfind('\n');
    start = start == std::string_view::npos ? 0 : start + 1;
    std::vector<std::string_view> shown;
    std::size_t next = start;
    if (start < text.size()) shown.push_back(line_from(text, start, next));
    while (next < text.size()) {
        std::string_view line = line_from(text, next, next);
        if (passed_over(line)) continue;
        if (!continues(line)) break;
        if (shown.size() == kMaxStatementLines) {
            shown.push_back(kLeftOut);
            break;
        }
        shown.push_back(line);
    }
    if (!shown.empty() && continues(shown.front())) {
        // the lines before, the last first: each ends at the line break
        // before `end`
        std::size_t left_out = 0;
        for (std::size_t end = start; end > 0;) {
            std::size_t stop = end - 1; // a line break
            std::size_t begin = stop == 0 ? 0 : text.rfind('\n', stop - 1);
            begin = begin == std::string_view::npos || stop == 0 ? 0 : begin + 1;
            std::string_view line = text.substr(begin, stop - begin);
            if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
            end = begin;
            if (continues(line)) {
                ++left_out;
                continue;
            }
            if (passed_over(line)) continue;
            if (left_out > 0) shown.insert(shown.begin(), kLeftOut);
            shown.insert(shown.begin(), line);
            break;
        }
    }
    std::string joined;
    for (std::size_t k = 0; k < shown.size(); ++k) {
        if (k > 0) joined += "\n";
        joined += shown[k];
    }
    return joined;
}

Hover hover(const std::vector<Place>& documents, editor::TextPlace at, bool wait) {
    Hover answer;
    // the place in each deck that holds it, and the index of its deck
    std::vector<Place> places;
    std::vector<std::size_t> decks;
    for (std::size_t k = 0; k < documents.size(); ++k) {
        Place place;
        if (!locate(documents[k], at, place)) continue;
        places.push_back(place);
        decks.push_back(k);
    }
    if (places.empty() || decks.front() != 0) return parasitic_hover(documents.front(), at, wait);
    Definition found = definition(places, wait);
    if (found.waits.waits) {
        answer.waits = found.waits;
        answer.waits.deck = decks[found.waits.deck];
        return answer;
    }
    if (!found.asks) return answer;
    const Reader& reader = places[found.deck].deck->reader();
    std::vector<std::string> parts;
    if (!found.found.empty()) {
        std::string text = statement_text(reader, found.asked, found.found.front());
        if (found.found.size() > 1) {
            text += "\n\n_The first of " + std::to_string(found.found.size()) +
                    " cards: HSPICE chooses one by the size of the device._";
        }
        parts.push_back(text);
    }
    // what is evaluated: an element (also from the key of one of its
    // parameters), or a name that is a parameter
    using Kind = Asked::Kind;
    Kind kind = found.asked.kind;
    bool is_param = !found.found.empty() && found.found.front().kind == Target::Kind::Param;
    bool names =
        kind != Kind::Include && kind != Kind::Pin && kind != Kind::Node && kind != Kind::Argument;
    if (kind == Kind::Element || kind == Kind::CalleeParam || (is_param && names)) {
        ScopeAnswer scope = scope_at(places, true, wait);
        switch (scope.result) {
        case ScopeAnswer::Result::Waits:
            answer.waits = scope.waits;
            answer.waits.deck = decks[scope.waits.deck];
            return answer;
        case ScopeAnswer::Result::Failed: parts.push_back("_No values: " + scope.why + "._"); break;
        case ScopeAnswer::Result::NoInstance: break;
        case ScopeAnswer::Result::Found:
            parts.push_back(values_text(reader, found.asked, scope.scoped, places));
            break;
        }
    }
    for (const std::string& part : parts) {
        if (answer.found) answer.text += "\n\n---\n\n";
        answer.text += part;
        answer.found = true;
    }
    return answer;
}

} // namespace spice::language
