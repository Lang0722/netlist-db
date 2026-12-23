// The public ParamScope: the definitions of one level, and the entry
// points of an evaluation.
#include <algorithm>
#include <cmath>
#include <utility>

#include "eval/evaluation.h"
#include "eval/scope_data.h"
#include "spice/eval.h"
#include "text/chars.h"

namespace spice {

ParamScope::ParamScope(ParHier parhier) : data_(std::make_unique<ScopeData>()) {
    data_->parhier = parhier;
    data_->top_session = std::make_unique<Session>();
    data_->session = data_->top_session.get();
}

ParamScope::ParamScope(std::unique_ptr<ScopeData> data) : data_(std::move(data)) {}
ParamScope::~ParamScope() = default;
ParamScope::ParamScope(ParamScope&&) noexcept = default;
ParamScope& ParamScope::operator=(ParamScope&&) noexcept = default;

ParamScope ParamScope::child(const ElementLine* line, const SubcktDef* def) const {
    auto data = std::make_unique<ScopeData>();
    data->parent = data_.get();
    data->height = data_->height + 1;
    data->line = line;
    data->def = def;
    data->parhier = data_->parhier;
    data->session = data_->session;
    return ParamScope(std::move(data));
}

ParHier ParamScope::parhier() const { return data_->parhier; }
void ParamScope::set_parhier(ParHier parhier) { data_->parhier = parhier; }
void ParamScope::set_creation_order(CreationOrder* order) { data_->session->order = order; }

CreationOrder::~CreationOrder() = default;

// ------------------------------------------------------------ definitions

void ParamScope::define(std::string_view key, ValueRef value, const Origin& origin) {
    data_->own.params[ascii_lower(key)] = Def::of(value, origin);
    data_->forget_values();
}

void ParamScope::define_function(std::string_view name, const std::vector<std::string_view>& args,
                                 ValueRef body, const Origin& origin) {
    Function function;
    for (std::string_view arg : args) function.args.push_back(ascii_lower(arg));
    function.body = Def::of(body, origin);
    data_->own.functions[ascii_lower(name)] = std::move(function);
    data_->forget_values();
}

void ParamScope::pass(std::string_view key, ValueRef value, const Origin& origin) {
    Def& def = data_->passed[ascii_lower(key)];
    // (a later value of a key takes the place of the first)
    const std::size_t place = def.place != 0 ? def.place : data_->passed.size();
    def = Def::of(value, origin);
    def.place = place;
    data_->forget_values();
}

void ParamScope::sweep(std::string_view key, ValueRef value, const Origin& origin) {
    data_->swept[ascii_lower(key)] = Def::of(value, origin);
    data_->forget_values();
}

bool ParamScope::use_shared(const void* id) {
    auto& shared = data_->session->shared;
    auto known = shared.find(id);
    if (known == shared.end()) return false;
    data_->shared = &known->second;
    return true;
}

void ParamScope::keep_shared(const void* id) {
    data_->shared = &(data_->session->shared[id] = std::move(data_->own));
    data_->own = Statements();
}

bool ParamScope::defines(std::string_view name) const {
    return data_->param(ascii_lower(name), Mode::Condition) != nullptr;
}

bool ParamScope::origin_of(std::string_view name, bool function, Origin& origin) const {
    std::string key = ascii_lower(name);
    if (function) {
        const ScopeData* holder = nullptr;
        const Function* found = find_function(*data_, key, holder);
        if (found == nullptr) return false;
        origin = found->body.origin;
        return true;
    }
    const Binding used = find_param(*data_, key, Mode::Value);
    if (used.level == nullptr) return false;
    const auto* declared = used.level->declared(key);
    origin = (declared != nullptr ? declared : used.def)->second.origin;
    return true;
}

bool ParamScope::own(std::string_view name, EvalResult& value, Origin& origin) const {
    const Params::value_type* def = data_->param(ascii_lower(name), Mode::Value);
    if (def == nullptr) return false;
    value = Evaluation(Mode::Value, nullptr).get(Binding{data_.get(), def});
    origin = def->second.origin;
    return true;
}

// ----------------------------------------------------------------- values

EvalResult ParamScope::get(std::string_view name, Trace* trace) const {
    EvalResult value = Evaluation(Mode::Value, nullptr).get(*data_, name);
    if (trace != nullptr) Evaluation(Mode::Value, trace).get(*data_, name);
    return value;
}

EvalResult ParamScope::eval(ValueRef value, Origin::Kind text, Trace* trace) const {
    if (value.is_number) return EvalResult::of(value.number);
    if (value.fault != Value::Fault::None) {
        return EvalResult::failed(fault_error(value.expr, value.fault));
    }
    return eval_text(value.expr, text, trace);
}

EvalResult ParamScope::eval_text(std::string_view expr, Origin::Kind text, Trace* trace) const {
    return Evaluation::value_of_text(*data_, expr, text, trace);
}

EvalResult ParamScope::eval_for_simulator(ValueRef value, std::string& expression) const {
    if (value.is_number || value.fault != Value::Fault::None) return eval(value);
    return Evaluation(Mode::Value, nullptr).for_simulator(*data_, value.expr, expression);
}

EvalResult ParamScope::eval_for_output(ValueRef value, const SimulatedNames& names,
                                       std::string& expression,
                                       std::vector<std::string>& outputs) const {
    if (value.is_number || value.fault != Value::Fault::None) return eval(value);
    Evaluation evaluation(Mode::Value, nullptr);
    return evaluation.for_output(*data_, value.expr, names, expression, outputs);
}

bool ParamScope::binding(std::string_view name, bool in_condition, EvalResult& value) const {
    const Mode mode = in_condition ? Mode::Condition : Mode::Value;
    const Binding used = find_param(*data_, ascii_lower(name), mode);
    if (used.level == nullptr) return false;
    value = Evaluation(mode, nullptr).get(*used.level, name);
    return true;
}

bool ParamScope::condition(std::string_view text, bool& holds, EvalError& error) const {
    EvalResult value = Evaluation(Mode::Condition, nullptr).raw_text(*data_, text);
    if (value.ok && std::isnan(value.value)) {
        value.ok = false;
        value.error.kind = EvalError::Kind::NotFinite;
        value.error.name.assign(text);
    }
    if (!value.ok) {
        error = std::move(value.error);
        return false;
    }
    holds = value.value != 0.0;
    return true;
}

std::vector<FarRead> ParamScope::far_reads() const {
    std::vector<FarRead> far = data_->session->far_reads();
    std::sort(far.begin(), far.end(),
              [](const FarRead& a, const FarRead& b) { return a.name < b.name; });
    return far;
}

const std::vector<StatisticalCall>& ParamScope::statistical_calls() const {
    return data_->session->statistical_calls();
}

} // namespace spice
