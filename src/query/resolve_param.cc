// The answer `resolve_param`.
#include "query/resolve_param.h"

#include <algorithm>

#include "query/element.h"
#include "query/other_runs.h"
#include "query/paths.h"
#include "query/show.h"
#include "query/values.h"
#include "spice/levels.h"
#include "text/chars.h"
#include "text/close_names.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

void add(std::vector<string>& caveats, std::vector<string> more) {
    for (string& caveat : more) caveats.push_back(std::move(caveat));
}

// False with `error` when the path names no instance scope: a device, an X
// line that makes no instance, the names that an included DSPF flattens
bool is_scope(const FoundPath& found, string_view asked, QueryError& error) {
    const string lower = ascii_lower(trim_end(trim_start(asked)));
    const string give = ", not a subckt instance: give the path of the instance that holds it (or "
                        "use resolve_element for its parameters)";
    if (found.flat.kind == FlatReading::Kind::Names) {
        const dspf::IncludedDspf& dspf = *found.flat.dspf;
        const string at = found.flat.at == 0 ? string("the top level")
                                             : ticked(lower.substr(0, found.flat.at - 1));
        return bad_argument(error,
                            ticked(lower) + " is no instance: the DSPF " + ticked(dspf.path()) +
                                ", included as the netlist of " + ticked(def_name(dspf.def())) +
                                ", flattens the levels below " + at +
                                ", so this level has no parameter scope of its own: its devices "
                                "are elements of " +
                                at + " whose names hold the path " +
                                ticked(found.flat.prefix + "…") +
                                " (resolve_element reads them), and the parameters there are "
                                "those of " +
                                at);
    }
    if (found.parasitic != nullptr) {
        const bool resistor = found.parasitic->letter == dspf::RcLetter::R;
        return bad_argument(error, ticked(lower) +
                                       (resistor ? " is a resistor" : " is a capacitor") + give);
    }
    if (found.element == nullptr || found.makes_instance) return true;
    const ElementLine& line = *found.element;
    if (line.kind() != RecordKind::SubcktCall) {
        return bad_argument(error, ticked(found.path) + " is a " +
                                       kind_name(line.kind(), line.name()) + give);
    }
    if (found.binds_to == nullptr) {
        return bad_argument(error, ticked(found.path) + " calls subckt " +
                                       ticked(line.text(line.subckt_call().subckt)) +
                                       ", which has no visible definition on this path "
                                       "(diagnostic `unresolved_subckt`): it has no scope");
    }
    return bad_argument(error, element_problems(found, false).front() + ": it has no scope");
}

// The parameter names that the levels of `found` define, close to `wanted`
std::vector<string> close_params(const FoundPath& found, string_view wanted) {
    std::vector<NameChoice> names;
    auto add_name = [&](string_view name) { names.push_back({name, string(name)}); };
    add_name("temper");
    for (std::size_t k = 0; k < found.levels.size(); ++k) {
        const PathStep& step = found.steps[k];
        if (step.line != nullptr) {
            for (const KeyValue& kv : step.line->subckt_call().params) {
                const string_view key = step.line->text(kv.key);
                if (!equals_ignore_case(key, "m")) add_name(key);
            }
        }
        const PathLevel& level = found.levels[k];
        for (const Item<KeyValue>* param :
             in_order(*level.level, *level.branches, &Level::params, &BlockPlace::params)) {
            add_name(param->text((*param)->key));
        }
        if (step.def != nullptr) {
            for (const KeyValue& kv : step.def->def->params) {
                add_name(text_of(step.def->file->text, kv.key));
            }
        }
    }
    return closest_names(wanted, names);
}

} // namespace

bool resolve_param(const Session& session, string_view scope_path, string_view name,
                   Resolved& answer, QueryError& error) {
    const string_view wanted = trim_end(trim_start(name));
    if (wanted.empty()) return bad_argument(error, "the parameter name is empty");
    return session.with_readers([&](Readers& readers) {
        FoundPath found;
        if (!find_path(session, readers, scope_path, PathWant::Instance, found, error) ||
            !is_scope(found, scope_path, error)) {
            return false;
        }
        const std::size_t level = found.levels.size() - 1;
        const ParamScope& scope = *found.levels[level].scope;
        const bool temper = equals_ignore_case(wanted, "temper");
        EvalResult known;
        if (!temper && !scope.binding(wanted, false, known)) {
            return not_found(error, "parameter", wanted, close_params(found, wanted));
        }
        std::vector<string> caveats = reading_caveats(found, scope_path);
        add(caveats, line_caveats(found, readers));
        if (session.root_kind() != RootKind::None || found.element != nullptr) {
            add(caveats, parhier_alter_caveats(session));
            add(caveats, path_alter_caveats(session, found));
        }
        const Values values(session, found);
        add(caveats, values.multiplier_caveats(level));
        answer = values.param(level, temper ? string_view("temper") : wanted);
        for (string& caveat : answer.caveats) {
            if (std::find(caveats.begin(), caveats.end(), caveat) == caveats.end()) {
                caveats.push_back(std::move(caveat));
            }
        }
        answer.caveats = std::move(caveats);
        return true;
    });
}

} // namespace spice::query
