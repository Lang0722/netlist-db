// The values that HSPICE rejects: read and evaluated where an instance
// reads them.
#include "elab/value_checks.h"

#include <initializer_list>
#include <unordered_map>
#include <unordered_set>

#include "eval/expr.h"
#include "eval/scope_data.h"
#include "hier/instance.h"
#include "models/mos_line.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string;
using std::string_view;
using Kind = RejectedValue::Kind;

// Whether `expr` reads the parameter `name` (in lower case) itself, not
// through another parameter
bool reads_name(const Expr& expr, const string& name) {
    if (expr.kind == Expr::Kind::Name) return expr.name == name;
    for (const Expr& part : expr.parts) {
        if (reads_name(part, name)) return true;
    }
    return false;
}

// The same for the expression `text`
bool reads_name(string_view text, string_view name) {
    Expr tree;
    EvalError error;
    return parse_expr(text, tree, error) && reads_name(tree, ascii_lower(name));
}

// An `l` card: HSPICE takes its last `level`, and an inductor needs level 3.
// A level that is an expression is not checked.
bool inductor_level_wrong(const Item<Model>& card) {
    const KeyValue* level = nullptr;
    for (const KeyValue& kv : card->params) {
        if (equals_ignore_case(card.text(kv.key), "level")) level = &kv;
    }
    if (level == nullptr) return true;
    return level->value.is_number() && level->value.as_number() != 3;
}

// The value of an R, C or L line, not a TC or another key
bool is_rcl_value(RecordKind kind, string_view name) {
    return (kind == RecordKind::Resistor && equals_ignore_case(name, "r")) ||
           (kind == RecordKind::Capacitor && equals_ignore_case(name, "c")) ||
           (kind == RecordKind::Inductor && equals_ignore_case(name, "l"));
}

} // namespace

string RejectedValue::key() const {
    string out;
    for (const string* part : {&value, &text, &name}) {
        out += std::to_string(part->size()) + ':';
        out += *part;
    }
    return out + std::to_string(static_cast<int>(kind)) + ':' + std::to_string(nodes);
}

void ValueChecks::element(const ElementLine& line, const InstancePath& path,
                          const Selector& selector, std::vector<RejectedValue>& out) {
    out.clear();
    if (line.kind() == RecordKind::Mosfet) {
        MosLine mos = selector.read(line, path);
        SelectError error;
        if (!mos.check(error) && error.kind == SelectError::Kind::TooManyNodes) {
            RejectedValue nodes;
            nodes.kind = Kind::MosfetNodes;
            nodes.nodes = error.count;
            out.push_back(std::move(nodes));
        }
        mosfet_values(mos, selector.options().wl, values_);
    } else {
        element_values(line, path, cards_, selector, values_);
    }

    const ParamScope& scope = *path.back().scope;
    for (const ElementValue& value : values_.values) {
        if (value.value.is_number) continue;
        EvalResult result = scope.eval(value.value, Origin::Kind::Element);
        if (result.ok) continue;
        const EvalError& error = result.error;
        bool statistical = error.kind == EvalError::Kind::Statistical;
        // A card of another type is not a parameter that is missing
        bool undefined =
            is_rcl_value(line.kind(), value.name) && error.kind == EvalError::Kind::Undefined &&
            reads_name(value.value.expr, error.name) &&
            cards_.line_card(path, line.kind(), error.name).status == LineCard::Status::NoCard;
        if (!statistical && !undefined) continue;
        RejectedValue problem;
        problem.kind = statistical ? Kind::Statistical : Kind::Undefined;
        problem.value = ascii_lower(value.name);
        problem.text.assign(value.value.expr);
        problem.name = error.name;
        out.push_back(std::move(problem));
    }

    if (values_.unread_value.is_set() && line.kind() == RecordKind::Resistor) {
        RejectedValue problem;
        problem.kind = Kind::NameThenModel;
        problem.value.assign(line.text(values_.unread_value));
        problem.name.assign(values_.model);
        out.push_back(std::move(problem));
    }
    if (line.kind() == RecordKind::Inductor && !values_.model.empty()) {
        LineCard card = cards_.line_card(path, RecordKind::Inductor, values_.model);
        if (card.status == LineCard::Status::Found && inductor_level_wrong(*card.card)) {
            RejectedValue problem;
            problem.kind = Kind::InductorLevel;
            problem.name.assign(card.card->text((*card.card)->name));
            out.push_back(std::move(problem));
        }
    }
}

void ValueChecks::passed(const ElementLine& line, const ParamScope& child,
                         std::vector<RejectedValue>& out) {
    out.clear();
    for (const KeyValue& kv : line.subckt_call().params) {
        string_view key = line.text(kv.key);
        if (is_multiplier(key)) continue;
        EvalResult result = child.get(key);
        if (result.ok || result.error.kind != EvalError::Kind::OverrideSelf) continue;
        RejectedValue problem;
        problem.kind = Kind::OverrideSelf;
        problem.value.assign(key);
        problem.text.assign(value_ref(*line.file, kv.value).expr);
        out.push_back(std::move(problem));
    }
}

std::vector<UndefinedTopParam> undefined_top_params(const Netlist& netlist,
                                                    const TopLevel& top) {
    std::unordered_set<string> in_later_runs;
    for (const Level& run : netlist.alters) {
        for (const Item<KeyValue>& param : run.params) {
            in_later_runs.insert(ascii_lower(param.text(param->key)));
        }
    }
    // The last definition of each name wins (golden `dup_param`)
    const std::vector<const Item<KeyValue>*> params =
        in_order(netlist.top, top.active.branches, &Level::params, &BlockPlace::params);
    std::unordered_map<string, const Item<KeyValue>*> last;
    string function;
    std::vector<string> args;
    for (const Item<KeyValue>* param : params) {
        string_view key = param->text((*param)->key);
        if (!function_key(key, function, args)) last[ascii_lower(key)] = param;
    }
    std::vector<UndefinedTopParam> out;
    for (const Item<KeyValue>* param : params) {
        string_view key = param->text((*param)->key);
        const Value& value = (*param)->value;
        auto at = last.find(ascii_lower(key));
        if (at == last.end() || at->second != param || !value.is_expr()) continue;
        EvalResult result = top.scope.get(key);
        if (result.ok || result.error.kind != EvalError::Kind::Undefined) continue;
        const string& name = result.error.name;
        string_view text = value_ref(*param->file, value).expr;
        if (in_later_runs.count(ascii_lower(name)) != 0 || !reads_name(text, name)) continue;
        UndefinedTopParam found;
        found.param = param;
        found.problem.value.assign(key);
        found.problem.text.assign(text);
        found.problem.name = name;
        out.push_back(std::move(found));
    }
    return out;
}

} // namespace spice
