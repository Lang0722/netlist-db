// The caveats of the `.alter` runs and of the sweeps of the analyses.
#include "query/other_runs.h"

#include <cmath>

#include "command_names.h"
#include "eval/expr.h"
#include "query/show.h"
#include "query/written.h"
#include "text/chars.h"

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

bool is_one_name(string_view text) {
    Expr expr;
    EvalError error;
    return parse_expr(text, expr, error) && expr.kind == Expr::Kind::Name;
}

// The words of an analysis command, as its parser read them
class Words {
  public:
    explicit Words(const Item<Command>& command) : command_(command) {}

    std::size_t size() const { return command_->tokens.size(); }

    // Trimmed; empty for a number or a `key=value`
    string_view text(std::size_t i) const {
        if (i >= size()) return {};
        const Token& token = command_->tokens[i];
        if (token.kind != Token::Kind::Value || !token.value.is_expr()) return {};
        return trim(command_.text(token.value.text()));
    }
    bool is(std::size_t i, string_view keyword) const {
        return equals_ignore_case(text(i), keyword);
    }
    bool is_key_value(std::size_t i) const {
        return i < size() && command_->tokens[i].kind == Token::Kind::KeyValue;
    }
    // A name that can be swept (a parameter, a source or `temp`), or empty
    string_view name(std::size_t i) const {
        string_view word = text(i);
        if (!is_one_name(word)) return {};
        for (string_view keyword : {"sweep", "data", "monte", "optimize", "lin", "dec", "oct",
                                    "poi", "param", "list", "results", "model"}) {
            if (equals_ignore_case(word, keyword)) return {};
        }
        return word;
    }
    // The count after `poi`: false when it is not a whole number the line can hold
    bool count(std::size_t i, std::size_t& n) const {
        if (i >= size()) return false;
        const Value& value = command_->tokens[i].value;
        if (command_->tokens[i].kind != Token::Kind::Value || !value.is_number()) return false;
        const double x = value.as_number();
        if (x < 0 || x > static_cast<double>(size()) || std::trunc(x) != x) return false;
        n = static_cast<std::size_t>(x);
        return true;
    }

  private:
    const Item<Command>& command_;
};

// The names that `.dc` sweeps: the first word, and the word after the values
// of the first sweep (three values, `lin`/`dec`/`oct` and three values, `poi`
// with its count and values, or `start=`, `stop=`, `step=`)
std::vector<string_view> dc_names(const Words& words) {
    std::vector<string_view> names;
    std::size_t i = 0;
    for (int sweep = 0; sweep < 2; ++sweep) {
        const string_view name = words.name(i);
        if (name.empty()) break;
        names.push_back(name);
        ++i;
        std::size_t points = 0;
        if (words.is(i, "lin") || words.is(i, "dec") || words.is(i, "oct")) {
            i += 4;
        } else if (words.is(i, "poi")) {
            if (!words.count(i + 1, points)) break;
            i += 2 + points;
        } else if (words.is_key_value(i)) {
            while (words.is_key_value(i)) ++i;
        } else {
            i += 3;
        }
    }
    return names;
}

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
    const std::vector<Level>& alters = session.netlist().alters;
    for (std::size_t k = 0; k < alters.size(); ++k) {
        for (const ElementLine& line : alters[k].elements) {
            if (!equals_ignore_case(line.name(), name)) continue;
            caveats.push_back(ticked(name) + " is changed by " +
                              alter_at(session, k, line.file, line.name_span().line) +
                              ": this answer describes the first run" + kAccumulate);
        }
    }
    return caveats;
}

std::vector<string> param_alter_caveats(const Session& session, string_view name) {
    std::vector<string> caveats;
    const std::vector<Level>& alters = session.netlist().alters;
    for (std::size_t k = 0; k < alters.size(); ++k) {
        for (const Item<KeyValue>& param : alters[k].params) {
            if (!equals_ignore_case(param.text(param->key), name)) continue;
            caveats.push_back(ticked(name) + " is changed by " +
                              alter_at(session, k, param.file, param->key.line) +
                              ": this is the first run's value" + kAccumulate);
        }
    }
    return caveats;
}

std::vector<string> function_alter_caveats(const Session& session, string_view name) {
    std::vector<string> caveats;
    const std::vector<Level>& alters = session.netlist().alters;
    for (std::size_t k = 0; k < alters.size(); ++k) {
        for (const Item<ParamFunction>& function : alters[k].functions) {
            if (!equals_ignore_case(function.text(function->name), name)) continue;
            caveats.push_back("the function " + ticked(name) + " is defined again by " +
                              alter_at(session, k, function.file, function->name.line) +
                              ": this is the first run's value");
        }
    }
    return caveats;
}

namespace {

// Calls `each` with the run (from 0) and the card of each `.model name` of
// the `.alter` blocks
template <typename Each>
void for_each_alter_model(const Session& session, string_view name, Each each) {
    const std::vector<Level>& alters = session.netlist().alters;
    for (std::size_t k = 0; k < alters.size(); ++k) {
        for (const Item<Model>& model : alters[k].models) {
            if (equals_ignore_case(model.text(model->name), name)) each(k, model);
        }
    }
}

} // namespace

std::vector<string> connect_alter_caveats(const Session& session,
                                          const std::function<bool(string_view)>& joins) {
    std::vector<string> caveats;
    const std::vector<Level>& alters = session.netlist().alters;
    for (std::size_t run = 0; run < alters.size(); ++run) {
        for (const Item<Connect>& c : alters[run].connects) {
            const string_view a = c.text(c->node1);
            const string_view b = c.text(c->node2);
            if (!joins(a) && !joins(b)) continue;
            caveats.push_back("`.connect " + string(a) + " " + string(b) + "` of " +
                              alter_at(session, run, c.file, c->node1.line) +
                              " joins these nodes in the later runs: this answer describes the "
                              "first run");
        }
    }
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
    const std::vector<Level>& alters = session.netlist().alters;
    for (std::size_t k = 0; k < alters.size(); ++k) {
        for (const Item<Option>& option : alters[k].options) {
            if (!equals_ignore_case(option.text(option->name), name)) continue;
            caveats.push_back("`.option " + string(name) + "` is set again by " +
                              alter_at(session, k, option.file, option->name.line) +
                              ": this is the first run's value");
        }
    }
    return caveats;
}

std::vector<string> parhier_alter_caveats(const Session& session) {
    std::vector<string> caveats;
    const bool local = session.top().scope.parhier() == ParHier::Local;
    const std::vector<Level>& alters = session.netlist().alters;
    for (std::size_t k = 0; k < alters.size(); ++k) {
        for (const Item<Option>& option : alters[k].options) {
            if (!equals_ignore_case(option.text(option->name), "parhier")) continue;
            caveats.push_back("`.option parhier` is set again by " +
                              alter_at(session, k, option.file, option->name.line) +
                              ": this answer uses the first run's parhier (" +
                              (local ? "local" : "global") +
                              "), and a later run can take other definitions" + kAccumulate);
        }
    }
    return caveats;
}

std::vector<string> temp_alter_caveats(const Session& session) {
    std::vector<string> caveats;
    const std::vector<Level>& alters = session.netlist().alters;
    for (std::size_t k = 0; k < alters.size(); ++k) {
        for (const Item<Command>& command : alters[k].commands) {
            if (command_of(command.text(command->name)) != "temp") continue;
            caveats.push_back("the temperature is set again by " +
                              alter_at(session, k, command.file, command->name.line) +
                              ": this is the first run's temperature");
        }
    }
    return caveats;
}

std::vector<string> swept_caveats(const Session& session, string_view name) {
    std::vector<string> caveats;
    const Level& top = session.netlist().top;
    auto add = [&](const Item<Command>& command, const string& sweeping, string via) {
        const string caveat = ticked(name) + " is swept by ." + sweeping + " at " +
                              loc_text(session, command.file, command->name.line) + via +
                              "; this is the nominal value, the one of the deck, which is the "
                              "`.op` value";
        for (const string& known : caveats) {
            if (known == caveat) return;
        }
        caveats.push_back(caveat);
    };
    auto read = [&](const Item<Command>& command, bool) {
        const string sweeping = command_of(command.text(command->name));
        if (sweeping != "dc" && sweeping != "tran" && sweeping != "ac" && sweeping != "noise") {
            return;
        }
        const Words words(command);
        std::vector<string_view> names;
        if (sweeping == "dc") names = dc_names(words);
        for (std::size_t i = 0; i < words.size(); ++i) {
            if (words.is(i, "sweep") && !words.name(i + 1).empty()) {
                names.push_back(words.name(i + 1));
            }
        }
        for (string_view swept : names) {
            if (equals_ignore_case(swept, name)) add(command, sweeping, string());
        }
        for (const Token& token : command->tokens) {
            const bool data = token.kind == Token::Kind::KeyValue && token.value.is_expr() &&
                              equals_ignore_case(command.text(token.text), "data");
            if (!data) continue;
            const string_view block_name = trim(command.text(token.value.text()));
            const Item<Data>* block = nullptr;
            if (!data_param(top, block_name, name, block)) continue;
            add(command, sweeping,
                " (a parameter of the `.data` block " + ticked(block->text((*block)->name)) +
                    " at " + loc_text(session, block->file, (*block)->name.line) + ")");
        }
    };
    for_each_written(top, &Level::commands, &BlockPlace::commands, read);
    return caveats;
}

} // namespace spice::query
