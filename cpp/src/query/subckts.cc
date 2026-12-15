#include "query/subckts.h"

#include <algorithm>

#include "query/defs.h"
#include "query/names.h"
#include "query/other_runs.h"
#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

// Sets `id` to the definition that `name` names (the rule of `find_def`).
// False with a "not found" error that suggests the close names, or the
// qualified names when a nested name is ambiguous.
bool subckt_by_name(const Database& db, string_view name, DefId& id, QueryError& error) {
    DefLookup found = find_def(db, name);
    switch (found.kind) {
    case DefLookup::Kind::Found:
        id = found.def;
        return true;
    case DefLookup::Kind::Ambiguous:
        return not_found(error, "subckt", name, std::move(found.names));
    case DefLookup::Kind::NotFound:
        break;
    }
    string_view wanted = trim_end(trim_start(name));
    // A plain name is compared with the plain names, and a qualified one
    // with the qualified names.
    bool plain = wanted.find('>') == string_view::npos;
    std::vector<string> qualified; // (the keys point into these)
    std::vector<DefId> active;
    for (std::uint32_t k = 1; k < db.defs.size(); ++k) {
        if (!def_active(db, DefId{k})) continue;
        active.push_back(DefId{k});
        qualified.push_back(def_name(db, DefId{k}));
    }
    std::vector<SuggestedName> names;
    for (std::size_t k = 0; k < active.size(); ++k) {
        string_view key = plain ? db.name(db.def(active[k]).name) : string_view(qualified[k]);
        names.push_back(SuggestedName{key, qualified[k]});
    }
    return not_found(error, "subckt", name, suggest_names(wanted, names));
}

// Whether `line` is an `.include` or `.lib` line
bool is_include_line(string_view line) {
    line = trim_start(line);
    return starts_with_ignore_case(line, ".inc") || starts_with_ignore_case(line, ".lib");
}

// The next line of `text` from `at` on, without its line end; `at` moves
// to the line after it. False at the end of the text.
bool next_line(string_view text, std::size_t& at, string_view& line) {
    if (at > text.size()) return false;
    std::size_t end = text.find('\n', at);
    if (end == string_view::npos) end = text.size();
    line = text.substr(at, end - at);
    at = end + 1;
    return true;
}

} // namespace

bool subckt_text(const Database& db, string_view name, const Page& page, SubcktText& answer,
                 QueryError& error) {
    DefId id;
    if (!subckt_by_name(db, name, id, error)) return false;
    const Def& def = db.def(id);
    const string_view file = db.files[def.text.file].text;

    // The whole lines of the definition, up to its last line with text
    const std::size_t from = def.text.start;
    std::size_t start = from == 0 ? string_view::npos : file.rfind('\n', from - 1);
    start = start == string_view::npos ? 0 : start + 1;
    const std::size_t last = from + trim_end(file.substr(from, def.text.end - from)).size();
    std::size_t end = file.find('\n', last);
    if (end == string_view::npos) end = file.size();
    const string_view text = file.substr(start, end - start);

    PageRange range;
    std::size_t total = static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n')) + 1;
    if (!page_range(total, page, range, error)) return false;
    answer.lines = paged<string>(range, page);
    std::size_t includes = 0;
    std::size_t at = 0;
    string_view line;
    for (std::size_t k = 0; next_line(text, at, line); ++k) {
        if (is_include_line(line)) ++includes;
        if (k < range.first || k >= range.last) continue;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        answer.lines.items.emplace_back(line);
    }

    const LocIdx loc{def.text.file, def.text_line};
    answer.name = def_name(db, id);
    answer.loc = loc_of(db, loc);
    std::size_t first_line = def.text_line + range.first;
    answer.first_line = first_line > UINT32_MAX ? UINT32_MAX : static_cast<std::uint32_t>(first_line);

    answer.caveats.clear();
    if (def.has_dup) {
        answer.caveats.push_back("HSPICE rejects this deck: `" + answer.name +
                                 "` is defined again at " + loc_text(db, def.first_dup) +
                                 " (golden `dup_subckt`). Queries use this (first) definition");
    }
    for (string& caveat : def_alter_caveats(db, id)) answer.caveats.push_back(std::move(caveat));
    if (std::find(db.missing_ends.begin(), db.missing_ends.end(), loc) != db.missing_ends.end()) {
        answer.caveats.push_back("The definition has no `.ends` (diagnostic `missing_ends`): the "
                                 "text goes to the `.end` line or to the end of the file");
    }
    if (includes > 0) {
        answer.caveats.push_back("The text has " + std::to_string(includes) +
                                 " `.include` or `.lib` line" + plural(includes, "", "s") +
                                 ": this answer does not show the text of those files. "
                                 "`subckt_info` gives the elements that they add");
    }
    return true;
}

} // namespace spice::query
