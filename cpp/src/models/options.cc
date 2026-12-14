#include "models/options.h"

#include <cstdlib>
#include <string>
#include <string_view>

#include "spice/levels.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// The number that `text` is, when all of it is a number in plain decimal
// form: `1`, `-0.5`, `1e-3`. No unit, no space.
bool plain_number(string_view text, double& out) {
    std::size_t at = starts_with_any(text, "+-") ? 1 : 0;
    // (the Rust version reads these words as numbers too)
    for (string_view word : {"inf", "infinity", "nan"}) {
        if (equals_ignore_case(text.substr(at), word)) {
            out = 1.0;
            return true;
        }
    }
    std::size_t digits = 0;
    while (at < text.size() && is_ascii_digit(text[at])) ++at, ++digits;
    if (at < text.size() && text[at] == '.') {
        ++at;
        while (at < text.size() && is_ascii_digit(text[at])) ++at, ++digits;
    }
    if (digits == 0) return false;
    if (at < text.size() && (text[at] == 'e' || text[at] == 'E')) {
        ++at;
        if (at < text.size() && (text[at] == '+' || text[at] == '-')) ++at;
        std::size_t exponent_digits = 0;
        while (at < text.size() && is_ascii_digit(text[at])) ++at, ++exponent_digits;
        if (exponent_digits == 0) return false;
    }
    if (at != text.size()) return false;
    out = std::strtod(std::string(text).c_str(), nullptr);
    return true;
}

// What one `.option wnflag` item sets. False when it sets nothing (an
// expression).
bool wnflag_item(const Item<Option>& option, bool& flag) {
    const Value& value = option->value;
    double number = 0;
    if (!value.is_set()) {
        flag = true;
    } else if (value.is_number()) {
        flag = value.as_number() != 0.0;
    } else if (plain_number(option.text(value.as_expr()), number)) {
        flag = number != 0.0;
    } else {
        return false;
    }
    return true;
}

bool is_named(const Item<Option>& option, string_view name) {
    return equals_ignore_case(option.text(option->name), name);
}

// `.option wl`: the last one of the first level that has one, the top
// level first, then the subckts and the branches inside it, and so on.
bool option_wl(const Level& top) {
    std::vector<const Level*> levels{&top};
    for (std::size_t at = 0; at < levels.size(); ++at) {
        const Level& level = *levels[at];
        for (auto option = level.options.rbegin(); option != level.options.rend(); ++option) {
            if (!is_named(*option, "wl")) continue;
            const Value& value = (*option)->value;
            return !value.is_set() || (value.is_number() && value.as_number() == 1.0);
        }
        for (const SubcktDef& def : level.subckts) levels.push_back(&def.body);
        for (const IfBlock& block : level.blocks) {
            for (const IfBranch& branch : block.branches) levels.push_back(&branch.level);
        }
    }
    return false;
}

} // namespace

ModelOptions model_options(const Level& top, const std::vector<const Level*>& active) {
    ModelOptions out;
    struct Number {
        string_view name;
        double* value;
    };
    const Number numbers[] = {
        {"scale", &out.scale}, {"scalm", &out.scalm}, {"defl", &out.defl}, {"defw", &out.defw}};
    for (const Item<Option>* option : in_order(top, active, &Level::options, &BlockPlace::options)) {
        const Value& value = (*option)->value;
        for (const Number& number : numbers) {
            if (value.is_number() && is_named(*option, number.name)) {
                *number.value = value.as_number();
            }
        }
        bool flag = false;
        if (is_named(*option, "wnflag") && wnflag_item(*option, flag)) out.wnflag = flag;
    }
    ModelOptions defaults;
    if (!(out.scale > 0.0)) out.scale = defaults.scale;
    if (!(out.scalm > 0.0)) out.scalm = defaults.scalm;
    if (!(out.defl > 0.0)) out.defl = defaults.defl;
    if (!(out.defw > 0.0)) out.defw = defaults.defw;
    out.wl = option_wl(top);
    return out;
}

} // namespace spice
