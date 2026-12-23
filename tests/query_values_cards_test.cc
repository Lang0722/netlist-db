// The parameters of a `.model` card in the instance of an element, as HSPICE
// has them. The decks measure `vth0` as the threshold LV9 of a MOSFET without
// a body or a short-channel effect, `rsh` with the current of a resistor, and
// `is` with that of a diode.
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "query_values.h"

using namespace query_values;
using std::string;

namespace {

struct CardValue {
    const char* deck;
    const char* path; // of the element
    const char* param;
    const char* card;
    double value;
};

const CardValue kCardValues[] = {
    // A card in a subckt is evaluated in each instance
    {"card_mac_global", "x1.m1", "vth0", "mn", 0.23},
    {"card_mac_global", "x2.m1", "vth0", "mn", 0.27},
    {"card_mac_local", "x1.m1", "vth0", "mn", 0.23},
    {"card_mac_local", "x2.m1", "vth0", "mn", 0.27},
    {"card_mac_global_top", "x1.m1", "vth0", "mn", 0.21},
    {"card_mac_global_top", "x2.m1", "vth0", "mn", 0.21},
    {"card_body_param", "x1.m0", "vth0", "nm", 0.3},
    {"card_body_param", "x2.m0", "vth0", "nm", 0.225},
    {"card_body_param", "x3.m0", "vth0", "nm", 0.25},
    {"card_func_global", "x1.m1", "vth0", "mf", 0.24},
    {"card_func_global", "x2.m1", "vth0", "mf", 0.3},
    {"card_diode", "x1.d1", "is", "dm", 1e-14},
    {"card_diode", "x2.d1", "is", "dm", 4e-14},
    // ... and a card above the element where the card is
    {"card_top_card_local", "x1.m1", "vth0", "mt", 0.21},
    {"card_top_card_local", "x2.m1", "vth0", "mt", 0.21},
    {"card_nested_local", "x1.x1.m1", "vth0", "mo", 0.23},
    {"card_nested_global", "x1.x1.m1", "vth0", "mo", 0.23},
    {"card_dynamic_local", "x1.x1.m1", "vth0", "md", 0.23},
    // The bins of a library with corners
    {"card_corner_tt", "x1.m0", "vth0", "nch.1", 0.5},
    {"card_corner_tt", "x2.m0", "vth0", "nch.2", 0.47},
    {"card_corner_ff", "x1.m0", "vth0", "nch.1", 0.45},
    {"card_corner_ff", "x2.m0", "vth0", "nch.2", 0.42},
    // `temper`, a statistical function in a `.param`, and a key given twice
    {"card_temper", "m1", "vth0", "mtp", 0.3},
    {"card_stat_param", "m1", "vth0", "ms", 0.25},
    {"card_dup_key", "m1", "vth0", "md2", 0.32},
    // The card of an R line is the nearest one on the instance path
    {"card_r_global", "x1.r1", "rsh", "rloc", 150},
    {"card_r_global", "x2.r1", "rsh", "rloc", 150},
    {"card_r_global", "r0", "rsh", "rtop", 100},
    {"card_r_local", "x1.r1", "rsh", "rloc", 30},
    {"card_r_local", "x2.r1", "rsh", "rloc", 60},
    {"card_r_local", "r0", "rsh", "rtop", 100},
    {"card_r_dynamic", "x1.x1.r1", "rsh", "rm", 300},
    {"card_r_dynamic", "x2.r1", "rsh", "rm", 200},
};

} // namespace

TEST(ValuesCards, AParameterIsAsInHspice) {
    for (const CardValue& want : kCardValues) {
        SCOPED_TRACE(string(want.deck) + " " + want.path);
        const ModelParams m =
            load_deck(want.deck).resolve_model(want.path, {want.param}, all_page()).get();
        EXPECT_EQ(m.card.name, want.card);
        // (of a key given twice HSPICE uses the last)
        ASSERT_FALSE(m.params.items.empty());
        ASSERT_TRUE(m.params.items.back().has_value) << m.params.items.back().unresolved;
        approx(m.params.items.back().value, want.value);
    }
}

// HSPICE stops at these: the name is defined only below the card
// ("Undefined parameter"), and `agauss` is directly in the card.
TEST(ValuesCards, ACardThatHspiceRejectsHasNoValue) {
    for (const auto& [deck, path] : {std::pair{"card_top_card_notop", "x1.m1"},
                                     std::pair{"card_stat_direct", "m1"}}) {
        SCOPED_TRACE(deck);
        const ModelParams m = load_deck(deck).resolve_model(path, {"vth0"}, all_page()).get();
        ASSERT_EQ(m.params.items.size(), 1u);
        EXPECT_FALSE(m.params.items[0].has_value);
    }
}
