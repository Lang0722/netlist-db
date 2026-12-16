#include "models/mos_line.h"

#include <algorithm>
#include <string>

#include "element/shared.h"
#include "spice/levels.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// The most nodes that HSPICE reads before the model name of a MOSFET
constexpr std::size_t kMaxMosfetNodes = 7;

// Whether a place after the model name holds a `key=value` parameter. Each
// such parameter takes a place and leaves an empty value there, so the
// empty values tell the order of the line.
bool is_key_place(const Value& value) { return value.is_expr() && value.as_expr().len == 0; }

// A place that gives no value: an empty one, `OFF`, or a lone `+`
bool is_empty_place(const ValueRef& value) {
    return !value.is_number && (value.expr.empty() || gives_no_value(value.expr));
}

// The place of a parameter that no place after the model name gives
constexpr std::size_t kNoPlace = static_cast<std::size_t>(-1);

// Which size the parameter `key` of a MOSFET line sets
SizeKey size_key(string_view key) {
    auto is = [key](string_view name) { return equals_ignore_case(key, name); };
    switch (key.size()) {
    case 1:
        return is("l") ? SizeKey::L : is("w") ? SizeKey::W : is("m") ? SizeKey::M : SizeKey::Other;
    case 2:
        return is("nf") ? SizeKey::Nf : SizeKey::Other;
    case 4:
        return is("nfin") ? SizeKey::Nfin : SizeKey::Other;
    case 6:
        return is("wnflag") ? SizeKey::Wnflag : is("wsheet") ? SizeKey::Wsheet : SizeKey::Other;
    default:
        return SizeKey::Other;
    }
}

// The name of a size in an error message
const char* size_name(SizeKey key) {
    static const char* const kNames[] = {"L", "W", "NF", "WNFLAG", "NFIN", "WSHEET", "M", ""};
    return kNames[static_cast<std::size_t>(key)];
}

SelectError eval_error(std::string what, EvalError error) {
    SelectError out;
    out.kind = SelectError::Kind::Eval;
    out.name = std::move(what);
    out.error = std::move(error);
    return out;
}

SelectError bad_size(const BadSize& bad) {
    SelectError out;
    out.kind = SelectError::Kind::BadSize;
    out.name = bad.what;
    out.value = bad.value;
    return out;
}

} // namespace

MosLine::MosLine(const ElementLine& line,
                 const std::function<bool(const std::string&)>& names_model)
    : line_(line), m_(line.mosfet()) {
    bool has_fourth = m_.nb.is_set();
    words_.reserve(m_.extra_nodes.size() + 2);
    if (has_fourth) words_.push_back(line.text(m_.nb));
    for (Span node : m_.extra_nodes) words_.push_back(line.text(node));
    words_.push_back(line.text(m_.model));
    keys_.reserve(m_.params.size());
    for (const KeyValue& kv : m_.params) keys_.push_back(size_key(line.text(kv.key)));

    model_ = words_.size() - 1;
    std::size_t first = has_fourth ? 1 : 0;
    for (std::size_t k = first; k < words_.size(); ++k) {
        if (names_model(ascii_lower(words_[k]))) {
            model_ = k;
            return;
        }
    }
    if (has_fourth && names_model(ascii_lower(words_[0]))) model_ = 0;
}

bool MosLine::check(SelectError& error) const {
    if (nodes() > kMaxMosfetNodes) {
        error = SelectError();
        error.kind = SelectError::Kind::TooManyNodes;
        error.name.assign(model_name());
        error.count = nodes();
        return false;
    }
    if (nodes() > 4) {
        string_view fifth = line_.text(m_.extra_nodes[0]);
        if (!fifth.empty() && is_ascii_digit(fifth.front())) {
            error = SelectError();
            error.kind = SelectError::Kind::DigitFifthWord;
            error.name.assign(model_name());
            error.word.assign(fifth);
            return false;
        }
    }
    return true;
}

string_view MosLine::node(std::size_t k) const {
    switch (k) {
    case 0: return line_.text(m_.nd);
    case 1: return line_.text(m_.ng);
    case 2: return line_.text(m_.ns);
    default: return words_[k - 3];
    }
}

bool MosLine::value_at(std::size_t position, ValueRef& out) const {
    std::size_t after = words_after();
    if (position < after) {
        string_view word = words_[model_ + 1 + position];
        double number = 0;
        out = plain_word(word, number) ? ValueRef::of_number(number) : ValueRef::of_expr(word);
    } else if (position - after < m_.positional.size()) {
        out = value_ref(*line_.file, m_.positional[position - after].value);
    } else {
        return false;
    }
    return !is_empty_place(out);
}

std::vector<ValueRef> MosLine::size_values() const {
    std::vector<ValueRef> values;
    for (std::size_t k = 0; k < m_.params.size(); ++k) {
        if (keys_[k] == SizeKey::Other) continue;
        values.push_back(value_ref(*line_.file, m_.params[k].value));
    }
    ValueRef placed;
    for (std::size_t position = 0; position < places(); ++position) {
        if (value_at(position, placed)) values.push_back(placed);
    }
    return values;
}

// The value of the parameter `key`, which the place `position` can also
// give (unless it is kNoPlace). HSPICE assigns the plain numbers first and then
// the expressions, each in the order of the line, and the last one stays:
// `1u 2u w=5u` has W=5u, and `1u k w=5u` has W=k.
bool MosLine::param(SizeKey key, std::size_t position, ValueRef& out) const {
    bool has_position = position != kNoPlace;
    // How many `key=value` parameters come before the place on the line
    std::size_t keys_before = 0;
    if (has_position && position > words_after()) {
        std::size_t places = std::min(position - words_after(), m_.positional.size());
        for (std::size_t k = 0; k < places; ++k) {
            if (is_key_place(m_.positional[k].value)) ++keys_before;
        }
        keys_before = std::min(keys_before, m_.params.size());
    }
    bool has_number = false, has_expression = false;
    ValueRef number, expression;
    auto take = [&](const ValueRef& value) {
        if (value.is_number) {
            number = value;
            has_number = true;
        } else {
            expression = value;
            has_expression = true;
        }
    };
    auto take_named = [&](std::size_t from, std::size_t to) {
        for (std::size_t k = from; k < to; ++k) {
            if (keys_[k] == key) take(value_ref(*line_.file, m_.params[k].value));
        }
    };
    take_named(0, keys_before);
    ValueRef placed;
    if (has_position && value_at(position, placed)) take(placed);
    take_named(keys_before, m_.params.size());

    if (has_expression) {
        out = expression;
    } else if (has_number) {
        out = number;
    }
    return has_expression || has_number;
}

bool MosLine::size(const ParamScope& scope, const ModelOptions& options, Size& out,
                   SelectError& error) const {
    // The value of `key`; `position`: the place after the model name that
    // gives it too, or kNoPlace. `found` tells whether the line gives one.
    auto value = [&](SizeKey key, std::size_t position, bool& found, double& v) {
        ValueRef ref;
        found = param(key, position, ref);
        if (!found) return true;
        EvalResult result = scope.eval(ref);
        if (!result.ok) {
            error = eval_error(size_name(key), std::move(result.error));
            return false;
        }
        v = result.value;
        return true;
    };
    bool found = false;
    double v = 0;
    Size size;
    if (!value(SizeKey::L, options.wl ? 1 : 0, found, v)) return false;
    size.l = (found ? v : options.defl) * options.scale;
    if (!value(SizeKey::W, options.wl ? 0 : 1, found, v)) return false;
    size.w = (found ? v : options.defw) * options.scale;
    if (!value(SizeKey::Nf, kNoPlace, found, v)) return false;
    size.nf = found ? v : 1.0;
    if (!value(SizeKey::Wnflag, kNoPlace, found, v)) return false;
    size.has_wnflag = found;
    size.wnflag = found && v != 0.0;
    if (!value(SizeKey::Nfin, kNoPlace, found, v)) return false;
    size.nfin = found ? v : 1.0;
    if (!value(SizeKey::Wsheet, kNoPlace, found, v)) return false;
    size.wsheet = (found ? v : 0.0) * options.scale;

    // The sizes that HSPICE stops at, then the multiplier M
    BadSize bad;
    if (size.is_bad(bad)) {
        error = bad_size(bad);
        return false;
    }
    if (!value(SizeKey::M, kNoPlace, found, v)) return false;
    if (found && is_bad_multiplier(v, bad)) {
        error = bad_size(bad);
        return false;
    }
    out = size;
    return true;
}

} // namespace spice
