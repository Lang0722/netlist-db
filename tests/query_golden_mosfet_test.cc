// MOSFET lines: the model word after the nodes, and the positional L and W
// (`.option wl`).
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "query_golden.h"

using namespace query_golden;
using std::string;

// The words after the fourth node of a MOSFET line: the first one that names
// a model of the deck is the model, the words before it are pins, and the
// words after it are the first values. HSPICE reads `M1 d g s b nch lv wv`
// with L=lv and W=wv (decks `q_positional_names`, `q_positional_mix`,
// `q_two_model_words`).
TEST(GoldenMosfet, ModelWordAfterNodes) {
    TempFolder folder;
    Net net = load_text(folder, "mos_model_word",
                        "* t\n.param lv=1u wv=2u adp=1p asp=2p\n.model nch nmos level=54\n"
                        "M1 d g s b nch lv wv\n"
                        "M2 d g s b nch lv 'wv*2'\n"
                        "M3 d g s b nch 'lv' 'wv'\n"
                        "M4 d g s b nch 1u wv\n"
                        "M5 d g s b nch lv 2u\n"
                        "M6 d g s b nch lv wv adp asp\n"
                        "V1 d 0 1\n.end\n");
    for (const auto& [path, w] : std::vector<std::pair<string, double>>{
             {"m1", 2e-6}, {"m2", 4e-6}, {"m3", 2e-6}, {"m4", 2e-6}, {"m5", 2e-6}, {"m6", 2e-6}}) {
        const ElementInfo info = net.element_info(path).get();
        EXPECT_EQ(info.model, "nch") << path;
        std::vector<string> pins;
        for (const PinNet& p : info.pins)
            pins.push_back(p.net);
        EXPECT_EQ(pins, (std::vector<string>{"d", "g", "s", "b"})) << path;
        approx(value(net, path, "l"), 1e-6);
        approx(value(net, path, "w"), w);
    }
    approx(value(net, "m6", "ad"), 1e-12);
    approx(value(net, "m6", "as"), 2e-12);
    EXPECT_EQ(net.summary().errors, 0u);
}

// `.option wl`, anywhere in the deck: the first value after the model is W
// and the second L. Keyed values do not change. HSPICE P-2019.06 on
// `M1 d g 0 0 nch 1u 2u`: W=1u, L=2u.
TEST(GoldenMosfet, OptionWlSwapsPositionalValues) {
    TempFolder folder;
    Net net = load_text(folder, "option_wl",
                        "* t\n.model nch nmos level=54\nM1 d g 0 0 nch 1u 2u\nM2 d g 0 0 nch l=1u "
                        "w=2u\nV1 d 0 1\n.subckt z a\n.option wl\n.ends\n.end\n");
    approx(value(net, "m1", "l"), 2e-6);
    approx(value(net, "m1", "w"), 1e-6);
    approx(value(net, "m2", "l"), 1e-6);
    approx(value(net, "m2", "w"), 2e-6);
    // an `.option wl` of an `.alter` block is not in the first run
    net = load_text(folder, "option_wl_alter",
                    "* t\n.model nch nmos level=54\nM1 d g 0 0 nch 1u 2u\nV1 d 0 1\n.op\n.alter\n"
                    ".option wl\n.end\n");
    approx(value(net, "m1", "l"), 1e-6);
    approx(value(net, "m1", "w"), 2e-6);
}
