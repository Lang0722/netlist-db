#include "models/mos_line.h"

#include <algorithm>
#include <string>

#include "element/shared.h"
#include "scan/number.h"
#include "spice/levels.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// Before the model name.
constexpr std::size_t kMaxMosfetNodes = 7;

// A `key=value` parameter takes a place and leaves an empty value there, so
// the empty values tell the order of the line.
bool is_key_place(const Value& value) { return value.is_expr() && value.text().len == 0; }

// An empty place, `OFF`, or a lone `+`.
bool is_empty_place(const ValueRef& value) {
    return !value.is_number && (value.expr.empty() || gives_no_value(value.expr));
}

constexpr std::size_t kNoPlace = static_cast<std::size_t>(-1);

const char* size_name(SizeKey key) {
    static const char* const kNames[] = {"L", "W", "NF", "WNFLAG", "NFIN", "WSHEET", "M", ""};
    return kNames[static_cast<std::size_t>(key)];
}

SelectError size_error(SelectError::Kind kind, std::string what) {
    SelectError out;
    out.kind = kind;
    out.name = std::move(what);
    return out;
}

} // namespace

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

MosLine::MosLine(const ElementLine& line,
                 const std::function<bool(const std::string&)>& names_model)
    : line_(line), m_(line.mosfet()) {
    bool has_fourth = m_.nb.is_set();
    words_.reserve(m_.extra_nodes.size() + 2);
    if (has_fourth) words_.push_back(m_.nb);
    words_.insert(words_.end(), m_.extra_nodes.begin(), m_.extra_nodes.end());
    words_.push_back(m_.model);
    keys_.reserve(m_.params.size());
    for (const KeyValue& kv : m_.params) keys_.push_back(size_key(line.text(kv.key)));

    model_ = words_.size() - 1;
    std::size_t first = has_fourth ? 1 : 0;
    for (std::size_t k = first; k < words_.size(); ++k) {
        if (names_model(ascii_lower(word(k)))) {
            model_ = k;
            return;
        }
    }
    if (has_fourth && names_model(ascii_lower(word(0)))) model_ = 0;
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
    default: return word(k - 3);
    }
}

bool MosLine::value_at(std::size_t position, ValueRef& out) const {
    std::size_t after = words_after();
    if (position < after) {
        string_view text = word(model_ + 1 + position);
        double number = 0;
        out = word_is_number(text, number) ? ValueRef::of_number(number) : ValueRef::of_expr(text);
    } else if (position - after < m_.positional.size()) {
        out = value_ref(*line_.file, m_.positional[position - after]);
    } else {
        return false;
    }
    return !is_empty_place(out);
}

Span MosLine::place_text(std::size_t position) const {
    std::size_t after = words_after();
    if (position < after) return words_[model_ + 1 + position];
    return m_.positional[position - after].text();
}

std::size_t MosLine::keys_before(std::size_t position) const {
    if (position <= words_after()) return 0;
    std::size_t places = std::min(position - words_after(), m_.positional.size());
    std::size_t keys = 0;
    for (std::size_t k = 0; k < places; ++k) {
        if (is_key_place(m_.positional[k])) ++keys;
    }
    return std::min(keys, m_.params.size());
}

// HSPICE assigns the plain numbers of a line first, then its expressions,
// each in line order, and the last one stays: `1u 2u w=5u` has W=5u, and
// `1u k w=5u` has W=k (decks `kx_*`, `ky_*`, `ma_*`, `mb_*`, `mc_*` of
// scripts/hspice_kit/rounds). So the value is the last expression of the
// line, else its last number.
bool MosLine::param(SizeKey key, std::size_t position, ValueRef& out) const {
    bool found = false;
    auto take = [&](const ValueRef& value) {
        // A number does not replace an expression.
        if (found && value.is_number && !out.is_number) return;
        out = value;
        found = true;
    };
    // In line order: the `key=value` parameters before the place, the
    // place, the parameters after it.
    std::size_t split = position == kNoPlace ? keys_.size() : keys_before(position);
    for (std::size_t k = 0; k < split; ++k) {
        if (keys_[k] == key) take(value_ref(*line_.file, m_.params[k].value));
    }
    ValueRef placed;
    if (position != kNoPlace && value_at(position, placed)) take(placed);
    for (std::size_t k = split; k < keys_.size(); ++k) {
        if (keys_[k] == key) take(value_ref(*line_.file, m_.params[k].value));
    }
    return found;
}

bool MosLine::size(const ParamScope& scope, const ModelOptions& options, Size& out,
                   SelectError& error) const {
    // `v` stays when the line does not give `key`.
    auto value = [&](SizeKey key, std::size_t position, double& v) {
        ValueRef ref;
        if (!param(key, position, ref)) return true;
        EvalResult result = scope.eval(ref, Origin::Kind::Element);
        if (!result.ok) {
            error = size_error(SelectError::Kind::Eval, size_name(key));
            error.error = std::move(result.error);
            return false;
        }
        v = result.value;
        return true;
    };
    // A size that HSPICE stops at
    auto stops_at = [&](const char* what, double v) {
        error = size_error(SelectError::Kind::BadSize, what);
        error.value = v;
        return false;
    };
    Size size;
    size.l = options.defl;
    size.w = options.defw;
    double per_finger = options.wnflag ? 1.0 : 0.0;
    double m = 1.0;
    if (!value(SizeKey::L, options.wl ? 1 : 0, size.l) ||
        !value(SizeKey::W, options.wl ? 0 : 1, size.w) ||
        !value(SizeKey::Nf, kNoPlace, size.nf) ||
        !value(SizeKey::Wnflag, kNoPlace, per_finger) ||
        !value(SizeKey::Nfin, kNoPlace, size.nfin) ||
        !value(SizeKey::Wsheet, kNoPlace, size.wsheet)) {
        return false;
    }
    size.l *= options.scale;
    size.w *= options.scale;
    size.wsheet *= options.scale;
    size.bin_w = per_finger != 0.0 && size.nf > 0.0 ? size.w / size.nf : size.w;

    // L not positive, W or NF negative, then M not positive (decks `m_l_neg`,
    // `m_l_zero`, `m_w_neg`, `m_nf_neg`, `m_m_zero`)
    if (size.l <= 0.0) return stops_at("L", size.l);
    if (size.w < 0.0) return stops_at("W", size.w);
    if (size.nf < 0.0) return stops_at("NF", size.nf);
    if (!value(SizeKey::M, kNoPlace, m)) return false;
    if (!(m > 0.0)) return stops_at("M", m);
    out = size;
    return true;
}

} // namespace spice
