// The caveats of the `.alter` runs and of the sweeps of the analyses.
#include "query/other_runs.h"

#include "query/show.h"
#include "query/written.h"
#include "text/chars.h"
#include "text/command_names.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

const char* const kAccumulate =
    " (golden `alter`: the changes of the `.alter` blocks accumulate over the runs)";

string alter_at(const Session& session, std::size_t run, const SourceFile* file,
                std::uint32_t line) {
    return ".alter #" + std::to_string(run + 1) + " at " + loc_text(session, file, line);
}

// ------------------------------------------------------------- sweeps

// The `.data` block `name` of the top level: where it is and whether it
// has the parameter `param`
bool data_param(const Level& top, string_view name, string_view param, const Item<Data>*& block) {
    for (const Item<Data>& data : top.data) {
        if (!equals_ignore_case(data.text(data->name), name)) continue;
        block = &data;
        bool has = false;
        for (Span column : data->params) has = has || equals_ignore_case(data.text(column), param);
        for (const DataFile& file : data->files) {
            for (const auto& column : file.columns) {
                has = has || equals_ignore_case(data.text(column.first), param);
            }
        }
        return has;
    }
    return false;
}

// Calls `each(run, item)` with the items of the list `list` of each `.alter`
// block (`run` from 0)
template <class T, class Each>
void for_each_alter(const Session& session, std::vector<T> Level::*list, Each each) {
    const std::vector<Level>& alters = session.netlist().alters;
    for (std::size_t run = 0; run < alters.size(); ++run) {
        for (const T& item : alters[run].*list) each(run, item);
    }
}

} // namespace

std::vector<string> subckt_alter_caveats(const Session& session, const SubcktDef& def) {
    std::vector<string> caveats;
    if (def.parent != nullptr) return caveats;
    const std::vector<Level>& alters = session.netlist().alters;
    for (std::size_t k = 0; k < alters.size(); ++k) {
        const SubcktDef* again = alters[k].find_subckt(def.name());
        if (again == nullptr) continue;
        caveats.push_back("subckt " + ticked(def.name()) + " is defined again by " +
                          alter_at(session, k, again->file, again->def->name.line) +
                          ": this answer describes the first run");
    }
    return caveats;
}

std::vector<string> line_alter_caveats(const Session& session, string_view name) {
    std::vector<string> caveats;
    for_each_alter(session, &Level::elements, [&](std::size_t k, const ElementLine& line) {
        if (!equals_ignore_case(line.name(), name)) return;
        caveats.push_back(ticked(name) + " is changed by " +
                          alter_at(session, k, line.file, line.name_span().line) +
                          ": this answer describes the first run" + kAccumulate);
    });
    return caveats;
}

std::vector<string> param_alter_caveats(const Session& session, string_view name) {
    std::vector<string> caveats;
    for_each_alter(session, &Level::params, [&](std::size_t k, const Item<KeyValue>& param) {
        if (!equals_ignore_case(param.text(param->key), name)) return;
        caveats.push_back(ticked(name) + " is changed by " +
                          alter_at(session, k, param.file, param->key.line) +
                          ": this is the first run's value" + kAccumulate);
    });
    return caveats;
}

std::vector<string> function_alter_caveats(const Session& session, string_view name) {
    std::vector<string> caveats;
    auto add = [&](std::size_t k, const Item<ParamFunction>& function) {
        if (!equals_ignore_case(function.text(function->name), name)) return;
        caveats.push_back("the function " + ticked(name) + " is defined again by " +
                          alter_at(session, k, function.file, function->name.line) +
                          ": this is the first run's value");
    };
    for_each_alter(session, &Level::functions, add);
    return caveats;
}

namespace {

// Calls `each` with the run (from 0) and the card of each `.model name` of
// the `.alter` blocks
template <typename Each>
void for_each_alter_model(const Session& session, string_view name, Each each) {
    for_each_alter(session, &Level::models, [&](std::size_t k, const Item<Model>& model) {
        if (equals_ignore_case(model.text(model->name), name)) each(k, model);
    });
}

} // namespace

std::vector<string> connect_alter_caveats(const Session& session,
                                          const std::function<bool(string_view)>& joins) {
    std::vector<string> caveats;
    for_each_alter(session, &Level::connects, [&](std::size_t run, const Item<Connect>& c) {
        const string_view a = c.text(c->node1);
        const string_view b = c.text(c->node2);
        if (!joins(a) && !joins(b)) return;
        caveats.push_back("`.connect " + string(a) + " " + string(b) + "` of " +
                          alter_at(session, run, c.file, c->node1.line) +
                          " joins these nodes in the later runs: this answer describes the "
                          "first run");
    });
    return caveats;
}

string model_alter_note(const Session& session, string_view name) {
    string note;
    for_each_alter_model(session, name, [&](std::size_t k, const Item<Model>& model) {
        note += ". `.alter #" + std::to_string(k + 1) + "` at " +
                loc_text(session, model.file, model->name.line) +
                " defines the model again (this is the first run)";
    });
    return note;
}

std::vector<string> model_alter_caveats(const Session& session, string_view name) {
    std::vector<string> caveats;
    for_each_alter_model(session, name, [&](std::size_t k, const Item<Model>& model) {
        caveats.push_back("`.alter #" + std::to_string(k + 1) + "` at " +
                          loc_text(session, model.file, model->name.line) +
                          " defines the card " + ticked(name) +
                          " again: this answer describes the first run");
    });
    return caveats;
}

std::vector<string> option_alter_caveats(const Session& session, string_view name) {
    std::vector<string> caveats;
    for_each_alter(session, &Level::options, [&](std::size_t k, const Item<Option>& option) {
        if (!equals_ignore_case(option.text(option->name), name)) return;
        caveats.push_back("`.option " + string(name) + "` is set again by " +
                          alter_at(session, k, option.file, option->name.line) +
                          ": this is the first run's value");
    });
    return caveats;
}

std::vector<string> parhier_alter_caveats(const Session& session) {
    std::vector<string> caveats;
    const bool local = session.top().scope.parhier() == ParHier::Local;
    for_each_alter(session, &Level::options, [&](std::size_t k, const Item<Option>& option) {
        if (!equals_ignore_case(option.text(option->name), "parhier")) return;
        caveats.push_back("`.option parhier` is set again by " +
                          alter_at(session, k, option.file, option->name.line) +
                          ": this answer uses the first run's parhier (" +
                          (local ? "local" : "global") +
                          "), and a later run can take other definitions" + kAccumulate);
    });
    return caveats;
}

std::vector<string> temp_alter_caveats(const Session& session) {
    std::vector<string> caveats;
    for_each_alter(session, &Level::commands, [&](std::size_t k, const Item<Command>& command) {
        if (command_of(command.text(command->name)) != "temp") return;
        caveats.push_back("the temperature is set again by " +
                          alter_at(session, k, command.file, command->name.line) +
                          ": this is the first run's temperature");
    });
    return caveats;
}

std::vector<string> swept_caveats(const Session& session, string_view name) {
    std::vector<string> caveats;
    const Level& top = session.netlist().top;
    auto read = [&](const Item<Analysis>& analysis, bool) {
        for (const Sweep& sweep : analysis->sweeps) {
            string via;
            const Item<Data>* block = nullptr;
            if (sweep.kind == Sweep::Kind::Data) {
                if (!data_param(top, analysis.text(sweep.name), name, block)) continue;
                via = " (a parameter of the `.data` block " +
                      ticked(block->text((*block)->name)) + " at " +
                      loc_text(session, block->file, (*block)->name.line) + ")";
            } else if (!equals_ignore_case(analysis.text(sweep.name), name)) {
                continue;
            }
            const string caveat = ticked(name) + " is swept by ." +
                                  command_of(analysis.text(analysis->name)) + " at " +
                                  loc_text(session, analysis.file, analysis->name.line) + via +
                                  "; this is the nominal value, the one of the deck, which is the "
                                  "`.op` value";
            append_new(caveats, {caveat});
        }
    };
    for_each_written(top, &Level::analyses, &BlockPlace::analyses, read);
    return caveats;
}

} // namespace spice::query
