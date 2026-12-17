#include "models/mos_line.h"

#include <algorithm>
#include <string>

#include "element/shared.h"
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

std::uint32_t key_bit(SizeKey key) { return 1u << static_cast<unsigned>(key); }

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
    if (has_fourth) words_.push_back(m_.nb);
    words_.insert(words_.end(), m_.extra_nodes.begin(), m_.extra_nodes.end());
    words_.push_back(m_.model);
    keys_.reserve(m_.params.size());
    for (const KeyValue& kv : m_.params) {
        keys_.push_back(size_key(line.text(kv.key)));
        keys_set_ |= key_bit(keys_.back());
    }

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
        out = plain_word(text, number) ? ValueRef::of_number(number) : ValueRef::of_expr(text);
    } else if (position - after < m_.positional.size()) {
        out = value_ref(*line_.file, m_.positional[position - after].value);
    } else {
        return false;
    }
    return !is_empty_place(out);
}

Span MosLine::place_text(std::size_t position) const {
    std::size_t after = words_after();
    if (position < after) return words_[model_ + 1 + position];
    return m_.positional[position - after].value.text();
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

std::size_t MosLine::keys_before(std::size_t position) const {
    if (position <= words_after()) return 0;
    std::size_t places = std::min(position - words_after(), m_.positional.size());
    std::size_t keys = 0;
    for (std::size_t k = 0; k < places; ++k) {
        if (is_key_place(m_.positional[k].value)) ++keys;
    }
    return std::min(keys, m_.params.size());
}

// HSPICE assigns the plain numbers of a line first, then its expressions,
// each in line order, and the last one stays: `1u 2u w=5u` has W=5u, and
// `1u k w=5u` has W=k (decks `kx_*`, `ky_*`, `ma_*`, `mb_*`, `mc_*` of
// scripts/hspice_kit/rounds). So the value is the last expression of the
// line, else its last number.
bool MosLine::param(SizeKey key, std::size_t position, ValueRef& out) const {
    // No parameter of the key: the place alone.
    if ((keys_set_ & key_bit(key)) == 0) return position != kNoPlace && value_at(position, out);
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
    // `found`: the line gives `key`.
    auto value = [&](SizeKey key, std::size_t position, bool& found, double& v) {
        ValueRef ref;
        found = param(key, position, ref);
        if (!found) return true;
        EvalResult result = scope.eval(ref, Origin::Kind::Element);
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

    // The sizes that HSPICE stops at, then M.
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
