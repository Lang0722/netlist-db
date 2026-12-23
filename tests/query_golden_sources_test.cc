// The `dc` of a source with no DC value: its function at t=0.
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "query_golden.h"

using namespace query_golden;
using std::string;

// The `dc` of a source with no DC value is its function's value at t=0 for
// the probed forms, with a caveat; other forms are unresolved.
TEST(GoldenSources, SourceDcRules) {
    TempFolder folder;
    Net net = load_text(folder, "src",
                        "* t\n.param v0=0.7\n"
                        "v1 1 0 PWL(0 'v0' 1n 1)\nv2 2 0 PWL(-1n 0 1n 1)\nv3 3 0 SIN(0.5 1 1meg 0 "
                        "0 30)\n"
                        "v4 4 0 AM(1 0.5 1k 1meg 1n)\nv5 5 0 AC 1\nv6 6 0 PULSE('v0*2' 1 0 1n)\n"
                        "v7 7 0 DC 0.25 SIN(0 1 1meg)\n"
                        "v8 8 0 dc 1 ac 2 90 pulse(0.5 1 0 1n 1n 5n 10n)\n.end\n");
    auto dc = [&](const string& path) { return param_of(net, path, "dc"); };
    Resolved r = dc("v1");
    EXPECT_EQ(value_of(r), 0.7);
    EXPECT_TRUE(caveats_hold(r, "t=0")) << joined(r.caveats);
    EXPECT_TRUE(dc("v2").has_value);
    approx(dc("v2").value, 0.5);
    EXPECT_TRUE(dc("v3").has_value);
    approx(dc("v3").value, 1.0);
    // AM before its delay: 0 (golden `src_delay_scale`)
    r = dc("v4");
    EXPECT_EQ(value_of(r), 0.0);
    EXPECT_TRUE(caveats_hold(r, "t=0")) << joined(r.caveats);
    const ElementParams ep = net.resolve_element("v5").get();
    EXPECT_EQ(value_of(param(ep, "dc")), 0.0);
    EXPECT_EQ(value_of(param(ep, "acphase")), 0.0);
    EXPECT_EQ(value_of(dc("v6")), 1.4);
    r = dc("v7");
    EXPECT_EQ(value_of(r), 0.25);
    EXPECT_TRUE(r.caveats.empty()) << joined(r.caveats);
    // the function itself has no single value
    const ElementParams v8 = net.resolve_element("v8").get();
    EXPECT_EQ(names_of(v8.params), (std::vector<string>{"dc", "pulse", "ac", "acphase"}));
    EXPECT_EQ(value_of(param(v8, "ac")), 2.0);
    EXPECT_EQ(value_of(param(v8, "acphase")), 90.0);
    EXPECT_TRUE(contains(unresolved(param(v8, "pulse")), "a pulse waveform has no single value"));
}

// A source function other than PULSE, EXP, SFFM, SIN, PWL and AM has no `dc`
// value at t=0 (golden/NOTES.md, "Choices not probed"); SFFM with 7
// arguments gives its offset (golden `sffm_phase`).
TEST(GoldenSources, SourceOtherFunctions) {
    TempFolder folder;
    Net net = load_text(folder, "pat", "* t\nv1 1 0 PAT(1 0 0 1n 1n 5n b1010)\nr1 1 0 1k\n.end\n");
    EXPECT_TRUE(contains(unresolved(param_of(net, "v1", "dc")), "not resolved"));
    EXPECT_EQ(value_of(param_of(golden("sffm_phase"), "v1", "dc")), 0.1);
}
