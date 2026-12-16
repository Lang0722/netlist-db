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
    data_->session = std::make_shared<Session>();
}

ParamScope::ParamScope(std::unique_ptr<ScopeData> data) : data_(std::move(data)) {}
ParamScope::~ParamScope() = default;
ParamScope::ParamScope(ParamScope&&) noexcept = default;
ParamScope& ParamScope::operator=(ParamScope&&) noexcept = default;

ParamScope ParamScope::child() const {
    auto data = std::make_unique<ScopeData>();
    data->parent = data_.get();
    data->height = data_->height + 1;
    data->parhier = data_->parhier;
    data->session = data_->session;
    return ParamScope(std::move(data));
}

ParHier ParamScope::parhier() const { return data_->parhier; }
void ParamScope::set_parhier(ParHier parhier) { data_->parhier = parhier; }

// ------------------------------------------------------------ definitions

void ParamScope::define(std::string_view key, ValueRef value) {
    std::string name;
    std::vector<std::string> args;
    if (function_key(key, name, args)) {
        own(data_->statements.functions)[name] = Function{std::move(args), Def::of(value)};
    } else {
        own(data_->statements.params)[ascii_lower(key)] = Def::of(value);
    }
    data_->forget_values();
}

void ParamScope::define_function(std::string_view name, const std::vector<std::string_view>& args,
                                 std::string_view body) {
    Function function;
    for (std::string_view arg : args) function.args.push_back(ascii_lower(arg));
    function.body = Def::of(ValueRef::of_expr(body));
    own(data_->statements.functions)[ascii_lower(name)] = std::move(function);
    data_->forget_values();
}

void ParamScope::set(std::string_view name, const EvalResult& value) {
    own(data_->statements.params)[ascii_lower(name)] = Def::of(value);
    data_->forget_values();
}

void ParamScope::pass(std::string_view key, ValueRef value) {
    data_->passed[ascii_lower(key)] = Def::of(value);
    data_->forget_values();
}

bool ParamScope::use_shared(const void* id) {
    auto& shared = data_->session->shared;
    auto known = shared.find(id);
    if (known == shared.end()) return false;
    data_->statements = known->second;
    data_->forget_values();
    return true;
}

void ParamScope::keep_shared(const void* id) { data_->session->shared[id] = data_->statements; }

bool ParamScope::defines(std::string_view name) const { return data_->binds(ascii_lower(name)); }

// ----------------------------------------------------------------- values

EvalResult ParamScope::get(std::string_view name) const {
    return Evaluation(Mode::Value).get(*data_, name);
}

EvalResult ParamScope::eval(ValueRef value) const {
    return value.is_number ? EvalResult::of(value.number) : eval_text(value.expr);
}

EvalResult ParamScope::eval_text(std::string_view expr) const {
    return Evaluation(Mode::Value).text(*data_, expr);
}

bool ParamScope::binding(std::string_view name, bool in_condition, EvalResult& value) const {
    Binding found = find_param(*data_, ascii_lower(name));
    if (found.level == nullptr) return false;
    Mode mode = in_condition ? Mode::Condition : Mode::Value;
    value = Evaluation(mode).get(*found.level, name);
    return true;
}

bool ParamScope::condition(std::string_view text, bool& holds, EvalError& error) const {
    EvalResult value = Evaluation(Mode::Condition).raw_text(*data_, text);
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

} // namespace spice
