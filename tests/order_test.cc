// The creation order of the instances (hier/order.h) and the creation-order
// rule of `.param` functions (spice/eval.h), on small forms of the golden
// cases `func_sticky_local`, `func_sticky_ovr_local`, `func_sticky_more_local`,
// `sticky_lazy_local`, `func_shadow_scope`, `func_shadow_more`,
// `builtin_body_global`, `builtin_local` and `rcl_quoted_sticky_local`.
#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "hier/order.h"
#include "spice/circuit.h"
#include "spice/models.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "temp_folder.h"

using namespace spice;

namespace {

struct Built {
    Deck deck;
    Netlist netlist;
    Circuit circuit;

    // The value of the resistor at `path`; NAN without one
    double r(const std::string& path) const {
        double value = NAN;
        circuit.for_each_instance([&](const Instance& x) {
            for (const PassiveDevice& d : x.cell->resistors) {
                if (x.full_name(d.name()) == path && d.has_value) value = d.value;
            }
        });
        return value;
    }
    bool has_problem(const std::string& path, const std::string& part) const {
        for (const ElabProblem& p : circuit.problems) {
            if (p.path == path && p.message.find(part) != std::string::npos) return true;
        }
        return false;
    }
    // The X line `name` of the top level or of the subckt `def`
    const ElementLine* x_line(const std::string& def, const std::string& name) const {
        const Level& level = def.empty() ? netlist.top : netlist.top.find_subckt(def)->body;
        for (const ElementLine& line : level.elements) {
            if (line.name() == name) return &line;
        }
        return nullptr;
    }
    // The path of X lines `def:name`, from the top level
    std::vector<InstanceStep> path(const std::vector<std::string>& lines) const {
        std::vector<InstanceStep> steps;
        for (const std::string& at : lines) {
            std::size_t colon = at.find(':');
            const ElementLine* line = x_line(at.substr(0, colon), at.substr(colon + 1));
            std::string_view subckt = line->text(line->subckt_call().subckt);
            steps.push_back(InstanceStep{line, netlist.top.find_subckt(subckt)});
        }
        return steps;
    }
};

std::unique_ptr<Built> build(const std::string& text) {
    TempFolder folder;
    auto built = std::make_unique<Built>();
    built->deck = parse_deck({folder.write("deck.sp", "* test\n" + text).string()});
    built->netlist = build_netlist(built->deck);
    elaborate(built->netlist, ElabOptions(), built->circuit);
    return built;
}

const std::string kLocal = ".option parhier=local\n"
                           ".param f(x)='x*2'\n";

} // namespace

TEST(CreationOrder, ByDepthThenByParentThenByXLine) {
    // `w` > `w2` > leafc is first in the text but at depth 3; the instance
    // under cf (depth 2) is created first (golden `func_sticky_more_local`).
    // In `wrap`, the later X line of an earlier parent comes before the
    // first X line of a later parent (`hier_dotted_collision_xline_order`).
    auto b = build(kLocal + ".subckt w a b\nxm a b w2\n.ends\n"
                            ".subckt w2 a b\nxl a b leafc\n.ends\n"
                            ".subckt cf a b\n.param f(x)='x*3'\nxl a b leafc\n.ends\n"
                            ".subckt leafc a b\nrc a b 'f(1)*1k'\n.ends\n"
                            ".subckt wrap a b\nxp a b filler\nxq a b leafc\n.ends\n"
                            ".subckt filler a b\nrf a b 1\n.ends\n"
                            ".subckt cg a b\n.param f(x)='x*3'\nxl a b leafc\n.ends\n"
                            "x0 1 0 w\nx1 1 0 cf\nx2 1 0 wrap\nx3 1 0 cg\n");
    InstanceOrder order(b->netlist, ParHier::Local);
    ASSERT_TRUE(order.any());
    EXPECT_TRUE(order.concerns("f"));
    EXPECT_FALSE(order.concerns("g"));
    TextUnit body;
    // x1.xl is the first instance of leafc: none before it
    EXPECT_EQ(order.earlier(b->path({":x1", "cf:xl"}), body, "f"), EarlierCalls::None);
    // x2.xq, created after it, finds none and takes the top-level f
    EXPECT_EQ(order.decided(), 0u);
    // before x3.xl: x1.xl (finds cf's f), then x2.xq (finds none)
    EXPECT_EQ(order.earlier(b->path({":x3", "cg:xl"}), body, "f"), EarlierCalls::LaterFoundNone);
    // before x0.xm.xl (depth 3): x2.xq, which finds none, among others
    EXPECT_EQ(order.earlier(b->path({":x0", "w:xm", "w2:xl"}), body, "f"),
              EarlierCalls::LaterFoundNone);
    EXPECT_EQ(order.asked(), 3u);
    EXPECT_EQ(order.decided(), 2u);
    // The values: cf's and cg's f where no earlier instance found none
    EXPECT_EQ(b->r("x1.xl.rc"), 3000.0);
    EXPECT_EQ(b->r("x2.xq.rc"), 2000.0);
    EXPECT_EQ(b->r("x3.xl.rc"), 2000.0);
    EXPECT_EQ(b->r("x0.xm.xl.rc"), 2000.0);
}

TEST(CreationOrder, TheTopLevelFunctionSticks) {
    // golden `func_sticky_local`
    auto b = build(kLocal + ".subckt w a b\nxl a b leafc\n.ends\n"
                            ".subckt cf a b\n.param f(x)='x*3'\nxl a b leafc\n.ends\n"
                            ".subckt leafc a b\nrc a b 'f(1)*1k'\n.ends\n"
                            "x0 10 0 w\nx1 11 0 cf\n"
                            ".subckt w2 a b\nxl a b leafd\n.ends\n"
                            ".subckt cf2 a b\n.param f(x)='x*3'\nxl a b leafd\n.ends\n"
                            ".subckt leafd a b\nrd a b 'f(1)*1k'\n.ends\n"
                            "x3 13 0 cf2\nx4 14 0 w2\n");
    EXPECT_EQ(b->r("x0.xl.rc"), 2000.0);
    EXPECT_EQ(b->r("x1.xl.rc"), 2000.0);
    EXPECT_EQ(b->r("x3.xl.rd"), 3000.0);
    EXPECT_EQ(b->r("x4.xl.rd"), 2000.0);
}

TEST(CreationOrder, AnyEarlierInstanceCounts) {
    // golden `func_sticky_ovr_local` (3): under cf6, then w6, then cf6 again
    auto b = build(kLocal + ".subckt leafb a b\nrb a b 'f(1)*1k'\n.ends\n"
                            ".subckt cf6 a b\n.param f(x)='x*3'\nxl a b leafb\n.ends\n"
                            ".subckt w6 a b\nxl a b leafb\n.ends\n"
                            "x4 14 0 cf6\nx5 15 0 w6\nx6 16 0 cf6\n");
    EXPECT_EQ(b->r("x4.xl.rb"), 3000.0);
    EXPECT_EQ(b->r("x5.xl.rb"), 2000.0);
    EXPECT_EQ(b->r("x6.xl.rb"), 2000.0);
}

TEST(CreationOrder, TheUnitIsTheTextAnInstanceEvaluates) {
    // golden `func_sticky_ovr_local` (1), (2), `sticky_lazy_local` (1), (2),
    // (5), `rcl_quoted_sticky_local`: an overridden default does not count, an
    // untaken branch and an unused body `.param` do, and an X-line value is
    // of its line.
    auto b = build(kLocal + ".subckt w4 a b\nxl a b leafd v=5k\n.ends\n"
                            ".subckt cf4 a b\n.param f(x)='x*3'\nxl a b leafd\n.ends\n"
                            ".subckt leafd a b v='f(1)*1k'\nrd a b v\n.ends\n"
                            "x0 10 0 w4\nx1 11 0 cf4\n"
                            ".subckt mo a b\nxl a b leafo v='f(1)*1k'\n.ends\n"
                            ".subckt leafo a b v=1\nro a b v\n.ends\n"
                            ".subckt w5 a b\nxm a b mo\n.ends\n"
                            ".subckt cf5 a b\n.param f(x)='x*3'\nxm a b mo\n.ends\n"
                            "x2 12 0 w5\nx3 13 0 cf5\n"
                            ".subckt lq a b s=1\nrq a b 's ? 5k : f(1)*1k'\n.ends\n"
                            ".subckt wq a b\nxl a b lq\n.ends\n"
                            ".subckt cq a b\n.param f(x)='x*3'\nxl a b lq s=0\n.ends\n"
                            "x4 14 0 wq\nx5 15 0 cq\n"
                            ".subckt lu a b s=1\n.param u='f(1)*1k'\nru a b 's>0 ? 5k : u'\n"
                            ".ends\n"
                            ".subckt wu a b\nxl a b lu u=1k s=0\n.ends\n"
                            ".subckt wv a b\nxl a b lu s=1\n.ends\n"
                            ".subckt cu a b\n.param f(x)='x*3'\nxl a b lu s=0\n.ends\n"
                            "x6 16 0 wu\nx7 17 0 cu\nx8 18 0 wv\nx11 21 0 cu\n"
                            ".subckt w3 a b\nxl a b leafo v='f(1)*1k'\n.ends\n"
                            ".subckt cf3 a b\n.param f(x)='x*3'\nxl a b leafo v='f(1)*1k'\n.ends\n"
                            "x9 19 0 w3\nx10 20 0 cf3\n");
    EXPECT_EQ(b->r("x0.xl.rd"), 5000.0);
    EXPECT_EQ(b->r("x1.xl.rd"), 3000.0);
    EXPECT_EQ(b->r("x2.xm.xl.ro"), 2000.0);
    EXPECT_EQ(b->r("x3.xm.xl.ro"), 2000.0);
    EXPECT_EQ(b->r("x4.xl.rq"), 5000.0);
    EXPECT_EQ(b->r("x5.xl.rq"), 2000.0);
    // x6.xl overrides `u`: x7.xl is the first that evaluates it; x8.xl does
    // not use it, and comes before x11.xl
    EXPECT_EQ(b->r("x6.xl.ru"), 1000.0);
    EXPECT_EQ(b->r("x7.xl.ru"), 3000.0);
    EXPECT_EQ(b->r("x8.xl.ru"), 5000.0);
    EXPECT_EQ(b->r("x11.xl.ru"), 2000.0);
    EXPECT_EQ(b->r("x9.xl.ro"), 2000.0);
    EXPECT_EQ(b->r("x10.xl.ro"), 3000.0);
}

TEST(CreationOrder, PerFunctionNameAndNotInFunctionBodies) {
    // golden `func_sticky_more_local` (2), `sticky_lazy_local` (3)
    auto b = build(kLocal + ".param g(x)='x*4'\n"
                            ".subckt wg a b\n.param g(x)='x*5'\nxl a b leafg\n.ends\n"
                            ".subckt cfg a b\n.param f(x)='x*3'\n.param g(x)='x*7'\n"
                            "xl a b leafg\n.ends\n"
                            ".subckt leafg a b\nrf a b 'f(1)*1k'\nrg a b 'g(1)*1k'\n.ends\n"
                            "x2 12 0 wg\nx3 13 0 cfg\n"
                            ".subckt ch a b\n.param h(x)='f(x)*1k'\nrh a b 'h(1)'\n.ends\n"
                            ".subckt w3 a b\nxc a b ch\n.ends\n"
                            ".subckt cf3 a b\n.param f(x)='x*3'\nxc a b ch\n.ends\n"
                            "x4 14 0 w3\nx5 15 0 cf3\n");
    EXPECT_EQ(b->r("x2.xl.rf"), 2000.0);
    EXPECT_EQ(b->r("x2.xl.rg"), 5000.0);
    EXPECT_EQ(b->r("x3.xl.rf"), 2000.0);
    EXPECT_EQ(b->r("x3.xl.rg"), 7000.0);
    EXPECT_EQ(b->r("x4.xc.rh"), 2000.0);
    EXPECT_EQ(b->r("x5.xc.rh"), 3000.0);
}

TEST(CreationOrder, ABuiltInName) {
    // golden `func_shadow_scope`, `func_shadow_more`, `builtin_body_global`
    auto b = build(".subckt ks a b\nrk a b 'sgn(1)*1k'\n.ends\n"
                   ".subckt cs a b\n.param sgn(x)='x*7'\nrs a b 'sgn(1)*1k'\nxk a b ks\n.ends\n"
                   "x2 12 0 cs\nx4 14 0 ks\n"
                   ".subckt ks2 a b\nrk2 a b 'sgn(1)*1k'\n.ends\n"
                   ".subckt cs2 a b\n.param sgn(x)='x*7'\nxk a b ks2\n.ends\n"
                   ".subckt wk a b\nxk a b ks2\n.ends\n"
                   "x7 17 0 cs2\nx8 18 0 wk\n"
                   ".subckt ch a b\n.param h(x)='sgn(x)*1k'\nrh a b 'h(1)'\n.ends\n"
                   ".subckt w3 a b\nxc a b ch\n.ends\n"
                   ".subckt cs3 a b\n.param sgn(x)='x*7'\nxc a b ch\n.ends\n"
                   "x9 19 0 w3\nx10 20 0 cs3\n");
    EXPECT_EQ(b->r("x2.rs"), 7000.0);
    EXPECT_EQ(b->r("x4.rk"), 1000.0);
    EXPECT_EQ(b->r("x2.xk.rk"), 1000.0);
    EXPECT_EQ(b->r("x7.xk.rk2"), 7000.0);
    EXPECT_TRUE(std::isnan(b->r("x8.xk.rk2")));
    EXPECT_TRUE(b->has_problem("x8.xk.rk2", "HSPICE rejects the deck"));
    EXPECT_EQ(b->r("x9.xc.rh"), 1000.0);
    EXPECT_EQ(b->r("x10.xc.rh"), 7000.0);
    // x7.xk finds cs2's sgn, and x8.xk, created after it, finds none: the
    // order tells x7.xk that HSPICE rejects the deck
    InstanceOrder order(b->netlist, ParHier::Global);
    TextUnit body;
    EXPECT_EQ(order.earlier(b->path({":x7", "cs2:xk"}), body, "sgn"), EarlierCalls::None);
    ASSERT_EQ(order.decided(), 1u);
    EXPECT_TRUE(order.last_decisions().back().after);
    EXPECT_EQ(order.last_decisions().back().first, "x8.xk");
}

TEST(CreationOrder, ABuiltInNameUnderLocal) {
    // golden `builtin_local` (1), (3)
    auto b = build(".option parhier=local\n.param sgn(x)='x*2'\n"
                   ".subckt ks a b\nrk a b 'sgn(1)*1k'\n.ends\n"
                   ".subckt w1 a b\nxk a b ks\n.ends\n"
                   ".subckt cs1 a b\n.param sgn(x)='x*7'\nxk a b ks\n.ends\n"
                   "x1 11 0 w1\nx2 12 0 cs1\n"
                   ".subckt ka a b\nra a b 'abs(1)*1k'\n.ends\n"
                   ".subckt ca a b\n.param abs(x)='x*4'\nxk a b ka\n.ends\n"
                   "x5 15 0 ka\nx6 16 0 ca\n");
    EXPECT_EQ(b->r("x1.xk.rk"), 2000.0);
    EXPECT_EQ(b->r("x2.xk.rk"), 2000.0);
    EXPECT_EQ(b->r("x5.ra"), 1000.0);
    EXPECT_EQ(b->r("x6.xk.ra"), 1000.0);
}

TEST(CreationOrder, NoRuleWithoutANameItConcerns) {
    // A top-level function under GLOBAL, or one that no subckt defines again
    auto b = build(".param f(x)='x*2'\n"
                   ".subckt cf a b\n.param f(x)='x*3'\nxl a b leaf\n.ends\n"
                   ".subckt leaf a b\nr1 a b 'f(1)*1k'\nr2 a b 'max(1,2)*1k'\n.ends\n"
                   "x0 1 0 leaf\nx1 1 0 cf\n");
    InstanceOrder order(b->netlist, ParHier::Global);
    EXPECT_FALSE(order.any());
    EXPECT_EQ(b->r("x1.xl.r1"), 2000.0);
    EXPECT_EQ(b->r("x1.xl.r2"), 2000.0);
}

TEST(CreationOrder, TheModelCountFollowsTheRule) {
    // leafm under cf at depth 2 is created before wl.xl, which finds no f, and
    // the one under cf > mid after it: the same key for the memo, other bins
    auto b = build(kLocal +
                   ".model nch.1 nmos level=54 lmin=1u lmax=2.5u wmin=0.1u wmax=10u\n"
                   ".model nch.2 nmos level=54 lmin=2.5u lmax=5u wmin=0.1u wmax=10u\n"
                   ".subckt leafm d g s\nm1 d g s s nch l='f(1)*1u' w=1u\n.ends\n"
                   ".subckt mid d g s\nxl d g s leafm\n.ends\n"
                   ".subckt cf d g s\n.param f(x)='x*3'\nxa d g s leafm\nxm d g s mid\n.ends\n"
                   ".subckt wl d g s\nxl d g s leafm\n.ends\n"
                   "x1 d g 0 cf\nx2 d g 0 wl\n");
    ModelUsage usage;
    ASSERT_TRUE(model_usage(b->netlist, "", usage));
    EXPECT_EQ(usage.mosfets, 3u);
    std::uint64_t first = 0, second = 0;
    for (const ModelUsage::Use& use : usage.models) {
        std::string name(use.model->text((*use.model)->name));
        if (name == "nch.1") first = use.mosfets;
        if (name == "nch.2") second = use.mosfets;
    }
    EXPECT_EQ(first, 2u);  // x1.xm.xl (2u), x2.xl (2u)
    EXPECT_EQ(second, 1u); // x1.xa (3u)
}
