#include "query/overview.h"

#include <algorithm>
#include <string>

#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

bool read_level(std::string_view text, LevelFilter& filter, QueryError& error) {
    const std::string name = ascii_lower(trim_end(trim_start(text)));
    filter.all = false;
    if (name == "error") {
        filter.level = Level::Error;
    } else if (name == "warning") {
        filter.level = Level::Warning;
    } else if (name == "info") {
        filter.level = Level::Info;
    } else {
        return bad_argument(error, "level `" + std::string(text) +
                                       "` is not one of `error`, `warning`, `info`");
    }
    return true;
}

Summary summary(const Database& db) {
    Summary answer;
    answer.files = db.distinct_files;
    for (std::size_t i = 1; i < db.defs.size(); ++i) {
        if (db.defs[i].alter != 0) ++answer.alter_definitions;
    }
    answer.definitions = db.defs.size() - 1 - answer.alter_definitions;
    switch (db.root.kind) {
    case Root::Kind::TopLevel: answer.root = "top-level"; break;
    case Root::Kind::Subckt: answer.root = "subckt:" + def_name(db, db.root.subckt); break;
    case Root::Kind::None: answer.root = "none"; break;
    }
    for (const Element& e : db.def(kRoot).elements) {
        if (e.alter == 0 && e.kind == ElemKind::Instance) ++answer.top_level_instances;
    }
    answer.has_expanded = db.hier.has_expanded;
    answer.expanded_devices = db.hier.expanded_devices;
    answer.expanded_instances = db.hier.expanded_instances;
    answer.expanded_note = db.hier.expanded_note;
    answer.expanded_parasitics = db.hier.expanded_parasitics;
    answer.parhier = db.parhier == Parhier::Global ? "global" : "local";
    answer.diagnostics_count = db.diags.size();
    answer.errors = static_cast<std::size_t>(
        std::count_if(db.diags.begin(), db.diags.end(),
                      [](const Diag& d) { return d.level == Level::Error; }));
    answer.alter_runs = db.alters.size();
    answer.top_level_connects = connect_statements(db, kRoot);
    return answer;
}

bool diagnostics(const Database& db, const LevelFilter& filter, const Page& page,
                 Paged<DiagnosticRow>& answer, QueryError& error) {
    std::vector<const Diag*> kept;
    for (const Diag& d : db.diags) {
        if (filter.all || d.level == filter.level) kept.push_back(&d);
    }
    PageRange range;
    if (!page_range(kept.size(), page, range, error)) return false;
    answer = paged<DiagnosticRow>(range, page);
    for (std::size_t i = range.first; i < range.last; ++i) {
        const Diag& d = *kept[i];
        DiagnosticRow item;
        item.level = level_name(d.level);
        item.code = d.code;
        item.message = d.message;
        item.has_loc = d.has_loc;
        if (d.has_loc) item.loc = loc_of(db, d.loc);
        answer.items.push_back(std::move(item));
    }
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

} // namespace spice::query
