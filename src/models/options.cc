#include "models/options.h"

#include <string_view>

#include "scan/number.h"
#include "spice/levels.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

bool is_named(const Item<Option>& option, string_view name) {
    return equals_ignore_case(option.text(option->name), name);
}

// The last `.option wl` of the first level that has one, breadth-first
// from the top level through subckts and branches.
bool option_wl(const Level& top) {
    std::vector<const Level*> levels{&top};
    for (std::size_t at = 0; at < levels.size(); ++at) {
        const Level& level = *levels[at];
        for (auto option = level.options.rbegin(); option != level.options.rend(); ++option) {
            const Value& value = (*option)->value;
            // Only `wl` and `wl=1` set the option.
            if (is_named(*option, "wl")) {
                return !value.is_set() || (value.is_number() && value.as_number() == 1.0);
            }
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
    const ModelOptions defaults;
    struct Number {
        string_view name;
        double* value;
        double otherwise; // for a number that is not above 0
    };
    const Number numbers[] = {{"scale", &out.scale, defaults.scale},
                              {"scalm", &out.scalm, defaults.scalm},
                              {"defl", &out.defl, defaults.defl},
                              {"defw", &out.defw, defaults.defw}};
    auto options = in_order(top, active, &Level::options, &BlockPlace::options);
    for (const Item<Option>* option : options) {
        const Value& value = (*option)->value;
        for (const Number& number : numbers) {
            if (value.is_number() && is_named(*option, number.name)) {
                const double given = value.as_number();
                *number.value = given > 0.0 ? given : number.otherwise;
                if (number.value == &out.scale) out.scale_option = option;
            }
        }
        if (is_named(*option, "wnflag")) {
            // Alone, a number, or a number in quotes; else it sets nothing.
            double number = 1.0;
            if (value.is_number()) number = value.as_number();
            if (!value.is_expr() || word_is_number(option->text(value.text()), number)) {
                out.wnflag = number != 0.0;
            }
        }
    }
    out.wl = option_wl(top);
    return out;
}

} // namespace spice
