#include "query/subckts.h"

#include <algorithm>

#include "query/defs.h"
#include "query/dspf/parasitics.h"
#include "query/dspf/reread.h"
#include "query/names.h"
#include "query/other_runs.h"
#include "query/rcl.h"
#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

// Why the definition `id` has no number of copies, or a caveat on the
// number; empty when there is nothing to say.
string copies_note(const Database& db, DefId id) {
    const Def& def = db.def(id);
    switch (db.hier.defs[id.index].copies.kind) {
    case Copies::Kind::Count:
        if (!def.has_dup) return "";
        return "HSPICE rejects this deck: `" + def_name(db, id) + "` is defined again at " +
               loc_text(db, def.first_dup) + ". The counts use this (first) definition";
    case Copies::Kind::Cycle:
        return "call cycle: a definition is instantiated inside an instance of itself on an "
               "instance path through this one, and HSPICE rejects the deck (diagnostic "
               "`subckt_cycle`)";
    case Copies::Kind::Overflow:
        return "overflow";
    case Copies::Kind::NoRoot:
        return "no top-level instances";
    case Copies::Kind::TooLarge:
        return "too many lookup contexts";
    case Copies::Kind::Inactive:
        break;
    }
    if (def.dup_of != kNoDef) {
        return "duplicate definition: HSPICE rejects this deck. Queries use the first "
               "definition, at " +
               loc_text(db, db.def(def.dup_of).loc);
    }
    // it is written inside a second definition of a name
    DefId outer = def.parent;
    while (outer != kNoDef && db.def(outer).dup_of == kNoDef) outer = db.def(outer).parent;
    return "inside the duplicate definition `" + (outer == kNoDef ? "" : def_name(db, outer)) +
           "`, which queries do not use";
}

SubcktRow subckt_row(const Database& db, DefId id) {
    const Def& def = db.def(id);
    const DefHier& facts = db.hier.defs[id.index];
    SubcktRow row;
    row.name = def_name(db, id);
    row.ports = def.ports.size();
    row.devices = facts.devices;
    // (an analysis that stopped bound no X line)
    row.has_x_lines = !db.hier.too_large;
    row.x_lines = facts.x_lines;
    row.has_copies = facts.copies.has_count();
    row.copies = facts.copies.count;
    row.copies_note = copies_note(db, id);
    row.loc = loc_of(db, def.loc);
    return row;
}

// The devices of the definition `id` by type, most first: its element
// lines of the first run that are not X lines.
std::vector<DeviceGroup> devices_by_type(const Database& db, DefId id) {
    const Def& def = db.def(id);
    std::vector<DeviceGroup> groups;
    std::vector<std::vector<Sym>> models; // of each group, in the order of their first line
    for (std::size_t i = 0; i < def.elements.size(); ++i) {
        const Element& e = def.elements[i];
        if (e.alter != 0 || e.kind == ElemKind::Instance) continue;
        const string_view type = kind_name(e.kind, e.letter);
        std::size_t g = 0;
        while (g < groups.size() && groups[g].type != type) ++g;
        if (g == groups.size()) {
            groups.emplace_back();
            groups[g].type = type;
            models.emplace_back();
        }
        ++groups[g].count;
        const Sym model = elem_model(db, id, i);
        const bool is_new = model != kNoSym &&
                            std::find(models[g].begin(), models[g].end(), model) == models[g].end();
        if (is_new) {
            models[g].push_back(model);
            groups[g].models.emplace_back(db.name(model));
        }
    }
    std::sort(groups.begin(), groups.end(), [](const DeviceGroup& a, const DeviceGroup& b) {
        return a.count != b.count ? a.count > b.count : a.type < b.type;
    });
    return groups;
}

// The X lines of the first run of the definition `id` by the subckt name
// that they call, in the order of the first line of each name
std::vector<ChildCall> children(const Database& db, DefId id) {
    const Hier& hier = db.hier;
    const Def& def = db.def(id);
    std::vector<ChildCall> calls;
    std::vector<Sym> callees;              // of each call
    std::vector<std::vector<DefId>> bound; // of each call: the definitions its lines bind to
    std::uint32_t line = 0;                // the X line among those of the definition
    for (const Element& e : def.elements) {
        if (e.alter != 0 || e.kind != ElemKind::Instance || e.callee == kNoSym) continue;
        std::size_t c = 0;
        while (c < callees.size() && callees[c] != e.callee) ++c;
        if (c == callees.size()) {
            callees.push_back(e.callee);
            bound.emplace_back();
            calls.emplace_back();
            calls[c].subckt = db.name(e.callee);
            calls[c].analysed = !hier.too_large;
        }
        ++calls[c].x_lines;
        // (an analysis that stopped left the nodes without edges)
        for (std::uint32_t n = hier.too_large ? kNoNode : hier.first_node(id); n != kNoNode;
             n = hier.next_binding_node(n)) {
            const std::uint32_t target = hier.edges[hier.nodes[n].edges.start + line].target;
            if (target == kNoNode) {
                calls[c].unresolved = true;
            } else if (std::find(bound[c].begin(), bound[c].end(), hier.nodes[target].def) ==
                       bound[c].end()) {
                bound[c].push_back(hier.nodes[target].def);
            }
        }
        ++line;
    }
    for (std::size_t c = 0; c < calls.size(); ++c) {
        std::sort(bound[c].begin(), bound[c].end());
        for (DefId target : bound[c]) calls[c].binds_to.push_back(def_name(db, target));
    }
    return calls;
}

// What makes the answer of `subckt_info` for the definition `id` less
// certain
std::vector<string> info_caveats(const Database& db, DefId id) {
    const Def& def = db.def(id);
    const string name = def_name(db, id);
    std::vector<string> caveats;
    if (def.has_dup) {
        caveats.push_back("HSPICE rejects this deck: `" + name + "` is defined again at " +
                          loc_text(db, def.first_dup) +
                          " (golden `dup_subckt`). Queries use this (first) definition");
    }
    for (string& caveat : def_alter_caveats(db, id)) caveats.push_back(std::move(caveat));
    // the names of more than one element line of the definition
    const std::size_t dup_names = static_cast<std::size_t>(
        std::count_if(db.hier.dup_elements.begin(), db.hier.dup_elements.end(),
                      [&](const std::pair<DefId, Sym>& dup) { return dup.first == id; }));
    if (dup_names > 0) {
        caveats.push_back(std::to_string(dup_names) + " element name" + plural(dup_names, "", "s") +
                          " of `" + name + "` " + plural(dup_names, "names", "name") +
                          " more than one line (diagnostic `duplicate_element`): HSPICE rejects "
                          "the deck when an instance path reaches it. Queries use the first line");
    }
    for (string& caveat : dspf::below_scope_caveats(db, id)) caveats.push_back(std::move(caveat));
    return caveats;
}

// A definition in the list of `list_subckts`, with what the list is
// sorted by
struct ListedDef {
    string key; // the qualified name in lower case
    DefId id;

    bool operator<(const ListedDef& other) const {
        return key != other.key ? key < other.key : id < other.id;
    }
};

// Whether `a` comes before `b` in the order `sort`. Two definitions with
// the same number are in the order of their names.
bool listed_before(const Hier& hier, SubcktSort sort, const ListedDef& a, const ListedDef& b) {
    const DefHier& fa = hier.defs[a.id.index];
    const DefHier& fb = hier.defs[b.id.index];
    switch (sort) {
    case SubcktSort::Name:
        break;
    case SubcktSort::Copies:
        // the definitions with no number last
        if (fa.copies.has_count() != fb.copies.has_count()) return fa.copies.has_count();
        if (fa.copies.count != fb.copies.count) return fa.copies.count > fb.copies.count;
        break;
    case SubcktSort::Devices:
        if (fa.devices != fb.devices) return fa.devices > fb.devices;
        break;
    }
    return a < b;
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

bool list_subckts(const Database& db, string_view filter, SubcktSort sort, const Page& page,
                  Paged<SubcktRow>& answer, QueryError& error) {
    filter = trim_end(trim_start(filter));
    const bool glob = filter.find_first_of("*?") != string_view::npos;
    const string lower_filter = ascii_lower(filter);
    std::vector<ListedDef> listed;
    for (std::uint32_t i = 1; i < db.defs.size(); ++i) {
        if (db.defs[i].alter != 0) continue;
        string key = ascii_lower(def_name(db, DefId{i}));
        const bool kept = glob ? glob_matches(filter, key) : key.find(lower_filter) != string::npos;
        if (kept) listed.push_back({std::move(key), DefId{i}});
    }
    std::sort(listed.begin(), listed.end(), [&](const ListedDef& a, const ListedDef& b) {
        return listed_before(db.hier, sort, a, b);
    });

    PageRange range;
    if (!page_range(listed.size(), page, range, error)) return false;
    answer = paged<SubcktRow>(range, page);
    for (std::size_t k = range.first; k < range.last; ++k) {
        answer.items.push_back(subckt_row(db, listed[k].id));
    }
    return true;
}

bool subckt_info(const Database& db, string_view name, const Page& page, SubcktInfo& answer,
                 QueryError& error) {
    DefId id;
    if (!subckt_by_name(db, name, id, error)) return false;
    const Def& def = db.def(id);
    std::vector<std::size_t> first_run; // the indexes of its element lines of the first run
    for (std::size_t i = 0; i < def.elements.size(); ++i) {
        if (def.elements[i].alter == 0) first_run.push_back(i);
    }
    PageRange range;
    if (!page_range(first_run.size(), page, range, error)) return false;
    answer.elements = paged<ElementBrief>(range, page);
    for (std::size_t at = range.first; at < range.last; ++at) {
        const Element& e = def.elements[first_run[at]];
        const Sym model = elem_model(db, id, first_run[at]);
        ElementBrief brief;
        brief.name = db.name(e.name);
        brief.kind = kind_name(e.kind, e.letter);
        if (model != kNoSym) brief.model = db.name(model);
        if (e.callee != kNoSym) brief.callee = db.name(e.callee);
        brief.loc = loc_of(db, e.loc);
        answer.elements.items.push_back(std::move(brief));
    }

    const SubcktRow row = subckt_row(db, id);
    answer.name = row.name;
    answer.loc = row.loc;
    for (Sym port : def.ports) answer.ports.emplace_back(db.name(port));
    for (const ParamDef& p : def.defaults) answer.defaults.push_back(name_text(db, p));
    for (const ParamDef& p : def.params) {
        if (p.alter == 0) answer.params.push_back(name_text(db, p));
    }
    for (const FuncDef& f : def.funcs) {
        if (f.alter != 0) continue;
        std::vector<string> args;
        for (Sym arg : f.args) args.emplace_back(db.name(arg));
        answer.funcs.push_back(
            {string(db.name(f.name)) + "(" + join(args, ",") + ")", span_text(db, f.body)});
    }
    answer.devices_by_type = devices_by_type(db, id);
    answer.children = children(db, id);
    answer.has_x_lines = row.has_x_lines;
    answer.x_lines = row.x_lines;
    answer.has_copies = row.has_copies;
    answer.copies = row.copies;
    answer.copies_note = row.copies_note;
    answer.caveats = info_caveats(db, id);
    answer.has_parasitics = dspf::def_parasitics(db, id, answer.parasitics);
    answer.connects = connect_statements(db, id);
    return true;
}

std::vector<ConnectStatement> connect_statements(const Database& db, DefId def) {
    std::vector<ConnectStatement> statements;
    for (const ConnectDef& c : db.def(def).connects) {
        ConnectStatement statement;
        statement.node1 = db.name(c.node1);
        statement.node2 = db.name(c.node2);
        statement.loc = loc_of(db, c.loc);
        statement.alter = c.alter;
        statement.in_if = c.in_if();
        statements.push_back(std::move(statement));
    }
    return statements;
}

namespace {

// Sets `lines` to the page `page` of the lines of `text` (`range`: where
// the page is).
bool text_lines(string_view text, const Page& page, PageRange& range, Paged<string>& lines,
                QueryError& error) {
    const auto total = static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n')) + 1;
    if (!page_range(total, page, range, error)) return false;
    lines = paged<string>(range, page);
    std::size_t at = 0;
    string_view line;
    for (std::size_t k = 0; k < range.last && next_line(text, at, line); ++k) {
        if (k < range.first) continue;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        lines.items.emplace_back(line);
    }
    return true;
}

// The number of `.include` and `.lib` lines of `text`
std::size_t include_lines(string_view text) {
    std::size_t includes = 0;
    std::size_t at = 0;
    string_view line;
    while (next_line(text, at, line)) {
        if (is_include_line(line)) ++includes;
    }
    return includes;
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
    const LineMap& file_lines = db.files[def.text.file].lines;
    if (file_lines.is_identity()) {
        if (!text_lines(text, page, range, answer.lines, error)) return false;
    } else {
        // an included DSPF: the text left lines of the file out, so the
        // lines are read again from the file
        const auto text_line = 1 + std::count(file.begin(), file.begin() + last, '\n');
        const std::uint32_t last_line =
            file_lines.file_line(static_cast<std::uint32_t>(text_line));
        const std::size_t total = last_line < def.text_line ? 0 : last_line + 1 - def.text_line;
        if (!page_range(total, page, range, error)) return false;
        answer.lines = paged<string>(range, page);
        const auto first = static_cast<std::uint32_t>(def.text_line + range.first);
        const auto count = static_cast<std::uint32_t>(range.last - range.first);
        if (count > 0 && !dspf::file_lines(db, def.text.file, first, first + count - 1,
                                           answer.lines.items, error)) {
            return false;
        }
    }
    const std::size_t includes = include_lines(text);

    const LocIdx loc{def.text.file, def.text_line};
    answer.name = def_name(db, id);
    answer.loc = loc_of(db, loc);
    std::size_t first_line = def.text_line + range.first;
    answer.first_line =
        first_line > UINT32_MAX ? UINT32_MAX : static_cast<std::uint32_t>(first_line);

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
