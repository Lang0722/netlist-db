#include "query/dspf/element.h"

#include <string>
#include <utility>
#include <vector>

#include "query/dspf/reread.h"
#include "query/load.h"
#include "query/lower/lowering.h"
#include "query/names.h"
#include "query/paths/flat.h"
#include "query/show.h"
#include "spice/parser.h"
#include "text/chars.h"

namespace spice::query::dspf {

namespace {

using std::string;
using std::string_view;

// The instance (or the root) of a path whose definition has an included
// DSPF, where the parasitic names of the rest of the path are
struct DspfScope {
    Walk walk;
    std::size_t rest_at = 0; // where the rest of the path starts
    DefId def;
};

// Sets `scope` to the longest instance path of `full` before a `.` (or
// the root), when its definition has an included DSPF.
bool dspf_scope_of(const Database& db, string_view full, DspfScope& scope) {
    for (const ScopeCut& cut : scope_cuts(full)) {
        QueryError no_instance;
        if (!walk(db, cut.at, Want::Instance, scope.walk, no_instance)) continue;
        scope.def = scope.walk.scope_def();
        if (scope.def == kNoDef) continue;
        scope.rest_at = cut.rest_at;
        return included_dspf(db, scope.def) != nullptr;
    }
    return false;
}

// `walk_failed` for the rest of `full` from `rest_at` in the definition
// `def`. `close`: the close parasitic names of the first name of the
// rest, when they were read already; else null, and they are read (an
// error of that read is the error then).
bool walk_failed_in(const Database& db, DefId def, string_view full, std::size_t rest_at,
                    const std::vector<string>* close, QueryError& error) {
    if (error.kind != QueryError::Kind::NotFound) return false;
    const string_view rest = full.substr(rest_at);
    const string above = ascii_lower(full.substr(0, rest_at));
    const string_view segment = rest.substr(0, rest.find('.'));
    NamedLine named;
    if (close == nullptr) {
        if (!parasitic_named(db, def, segment, named, error)) return false;
        if (named.dspf != nullptr && segment.size() < rest.size()) {
            const char* kind = named.letter == RcLetter::R ? "resistor" : "capacitor";
            return bad_argument(error, "`" + above + ascii_lower(segment) + "` is a " + kind +
                                           ", not a subckt instance: the path cannot go on "
                                           "below it");
        }
        close = &named.close;
    }
    std::vector<SuggestedName> names;
    auto add = [&](string_view name) { names.push_back({name, above + ascii_lower(name)}); };
    for (const Element& e : db.def(def).elements) {
        if (e.alter == 0) add(db.name(e.name));
    }
    for (const string& name : *close) add(name);
    suggest_instead(error, suggest_names(segment, names));
    return false;
}

// The Sym of the name `name` of a kept line: that of the deck when it
// has the name
Sym kept_sym(const Database& db, string_view name) {
    Sym known;
    return db.names.find(name, known) ? known : db.kept.add_name(name);
}

// Sets `made` to the element of the parasitic statement `text` (at `at`,
// a line of `dspf`), lowered as the load lowers a line; its texts and
// lines are those of the file index `file`. False when the statement is
// no element.
bool lower_line(const Database& db, const IncludedDspf& dspf, const string& text, LocIdx at,
                std::uint32_t file, KeptElement& made) {
    LoadOptions options;
    options.path = db.files[dspf.file].path;
    options.title_line = TitleLine::No;
    ParseOptions parse;
    parse.title_line = options.title_line;
    parse.skip_prot = true;
    parse.threads = 1;
    parse.supply = [&](const string&, SuppliedText& supplied) {
        supplied.text.text = text;
        return true;
    };
    Deck deck = parse_deck({options.path}, parse);
    Database line;
    LoadError failed;
    Lowering lowering(deck, line);
    if (!lowering.run(options, failed) || line.def(kRoot).elements.empty()) return false;

    const Def& root = line.def(kRoot);
    const Element& e = root.elements[0];
    auto sym = [&](Sym name) { return name == kNoSym ? kNoSym : kept_sym(db, line.name(name)); };
    for (const Sym node : root.pins_of(e)) made.pins.push_back(sym(node));
    for (ParamDef param : root.params_of(e)) {
        param.name = sym(param.name);
        param.text.file = file;
        param.loc.file = file;
        param.alter = 0;
        made.params.push_back(param);
    }
    made.element = e;
    made.element.name = sym(e.name);
    made.element.model = sym(e.model);
    made.element.callee = sym(e.callee);
    made.element.pins = {0, static_cast<std::uint32_t>(made.pins.size())};
    made.element.params = {0, static_cast<std::uint32_t>(made.params.size())};
    made.element.loc.file = file;
    made.element.alter = 0;
    made.has_rcl_end = root.rcl_end(0, made.rcl_end);
    made.text = std::move(line.files[e.loc.file].text);
    made.at = at;
    return true;
}

// Sets `elem` to the kept element of the parasitic line `found` of the
// definition `def`, which is lowered on its first use.
bool keep_parasitic(const Database& db, DefId def, const NamedLine& found, std::uint32_t& elem,
                    QueryError& error) {
    const LocIdx at{found.dspf->file, found.line};
    auto make = [&](std::uint32_t file, KeptElement& made) {
        return lower_line(db, *found.dspf, found.statement, at, file, made);
    };
    switch (db.kept.keep(def, at, make, elem)) {
    case KeptElements::Keep::Kept: return true;
    case KeptElements::Keep::Full:
        return query_failed(error, QueryError::Kind::OverLimit,
                            std::to_string(kMaxKept) +
                                " parasitic elements were read again from the DSPF files since "
                                "the load, the most that a netlist keeps: load the deck again "
                                "to read more");
    case KeptElements::Keep::NotAnElement: break;
    }
    return bad_argument(error, "line " + std::to_string(found.line) + " of " +
                                   ticked(found.dspf->blocks.file) +
                                   ", a parasitic line, cannot be read as an element");
}

} // namespace

bool walk_element(const Database& db, string_view path, Walk& walked, QueryError& error) {
    if (walk(db, path, Want::Element, walked, error)) return true;
    const string_view full = trim_end(trim_start(path));
    DspfScope scope;
    if (db.included_dspf.empty() || !dspf_scope_of(db, full, scope)) return false;
    const string_view rest = full.substr(scope.rest_at);
    std::uint32_t elem = 0;
    bool found = db.kept.named(scope.def, rest, elem);
    std::vector<string> close;
    // a name asked again that named nothing is not looked for again
    if (!found && !db.kept.missed(scope.def, rest, close)) {
        NamedLine named;
        if (!parasitic_named(db, scope.def, rest, named, error)) return false;
        found = named.dspf != nullptr;
        if (found) {
            if (!keep_parasitic(db, scope.def, named, elem, error)) return false;
            db.kept.set_named(scope.def, rest, elem);
        } else {
            close = std::move(named.close);
            db.kept.set_missed(scope.def, rest, close);
        }
    }
    if (found) {
        walked = std::move(scope.walk);
        walked.to_element(elem, rest);
        return true;
    }
    // (the close names are those of the whole rest: of its first name
    // when the rest is one name)
    const bool one_name = rest.find('.') == string_view::npos;
    return walk_failed_in(db, scope.def, full, scope.rest_at, one_name ? &close : nullptr, error);
}

bool walk_failed(const Database& db, string_view path, QueryError& error) {
    const string_view full = trim_end(trim_start(path));
    DspfScope scope;
    const bool not_found = error.kind == QueryError::Kind::NotFound;
    if (!not_found || db.included_dspf.empty() || !dspf_scope_of(db, full, scope)) return false;
    return walk_failed_in(db, scope.def, full, scope.rest_at, nullptr, error);
}

} // namespace spice::query::dspf
