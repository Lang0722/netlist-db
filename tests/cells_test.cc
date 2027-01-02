// The walk that reads each different cell once (hier/cells.h).
#include <gtest/gtest.h>

#include <map>
#include <string>
#include <vector>

#include "elab/card_finder.h"
#include "hier/cells.h"
#include "spice/netlist.h"
#include "test_kit.h"

using namespace spice;
using namespace test_kit;

namespace {

// Keeps each cell as text: the values of its R lines, and the `vth0` of the
// card of its M lines, each computed where HSPICE computes it.
class TextReader : public CellWalk {
  public:
    explicit TextReader(const Netlist& netlist, bool share = true) : CellWalk(netlist, share) {
        run(nullptr);
    }

    // `text:instances` of each cell with the definition `def`
    std::map<std::string, Count> of(const std::string& def) const {
        const std::vector<Count> counts = copies({root()});
        std::map<std::string, Count> found;
        for (std::size_t k = 0; k < cells_.size(); ++k) {
            if (cells_[k].def == def) found[cells_[k].text] += counts[k];
        }
        return found;
    }
    std::size_t cells() const { return cells_.size(); }
    std::size_t levels_read = 0;

  protected:
    void enter() override {
        ++levels_read;
        const SubcktDef* def = path().back().def;
        reading_.push_back(Text{def == nullptr ? "" : std::string(def->name()), ""});
    }
    void element(const ElementLine& line) override {
        double value = 0;
        if (line.kind() == RecordKind::Resistor) {
            value = scope().eval(value_ref(*line.file, line.passive().word)).value;
        } else if (line.kind() == RecordKind::Mosfet) {
            std::size_t level = 0;
            const Item<Model>* card = find_card(path(), line.text(line.mosfet().model), level);
            ASSERT_NE(card, nullptr);
            const KeyValue& vth0 = (*card)->params[0];
            value = path()[level].scope->eval(value_ref(*card->file, vth0.value)).value;
        }
        reading_.back().text += std::string(line.name()) + "=" + std::to_string(value) + " ";
    }
    void not_followed(const ElementLine& line, const CallError&) override {
        reading_.back().text += std::string(line.name()) + "=none ";
    }
    void failed_condition(const ConditionError& failed) override {
        reading_.back().text += failed.error.message() + " ";
    }
    void leave() override {
        Digest content;
        content.add(reading_.back().text);
        if (new_cell(content)) cells_.push_back(reading_.back());
        reading_.pop_back();
    }

  private:
    struct Text {
        std::string def;
        std::string text;
    };
    std::vector<Text> reading_;
    std::vector<Text> cells_; // by CellId
};

using Cells = std::map<std::string, Count>;

} // namespace

TEST(Cells, EqualInstancesAreOneCell) {
    auto built = build(".subckt r1k a b r=1k\nR1 a b r\n.ends\n"
                       "X1 1 0 r1k\nX2 1 2 r1k r=1000\nX3 2 0 r1k r=2k\nX4 2 0 r1k r='2*1k'\n");
    TextReader reader(built->netlist);
    EXPECT_EQ(reader.of("r1k"), (Cells{{"R1=1000.000000 ", 2}, {"R1=2000.000000 ", 2}}));
}

// The instances of `leaf` have equal contents, and so have those of `mid`:
// what a value passed is called, or whether a line reads it, does not matter.
TEST(Cells, TheContentsDecide) {
    auto built = build(".subckt leaf a k=0 id=0\nR1 a 0 'k*0+5'\n.ends\n"
                       ".subckt mid a k=0\nX1 a leaf k=k id=k\n.ends\n"
                       "X1 1 mid k=1\nX2 1 mid k=2\nX3 1 mid k=3\n");
    TextReader reader(built->netlist);
    EXPECT_EQ(reader.of("leaf"), (Cells{{"R1=5.000000 ", 3}}));
    EXPECT_EQ(reader.cells(), 3u); // `leaf`, `mid` and the top level
}

// A card inside a subckt reads the parameters of the instance that holds it,
// also for a line in an instance below.
TEST(Cells, ACardAboveReadsItsInstance) {
    auto built = build(".subckt outer a k=1\n"
                       ".model nloc nmos vth0='0.25*k'\n"
                       ".subckt inner d\nM1 d d 0 0 nloc l=30n w=100n\n.ends\n"
                       "X1 a inner\n"
                       ".ends\n"
                       "Xa 1 outer k=1\nXb 2 outer k=2\nXc 3 outer k=1\n");
    TextReader reader(built->netlist);
    EXPECT_EQ(reader.of("inner"), (Cells{{"M1=0.250000 ", 2}, {"M1=0.500000 ", 1}}));
    EXPECT_EQ(reader.of("outer"), (Cells{{"", 3}}));
}

// The same when it is behind others that read none
TEST(Cells, OneOfManyCardsReadsItsInstance) {
    auto built = build(".subckt outer a k=1\n"
                       ".model n1 nmos vth0=0.1 tox=1n\n"
                       ".model n2 nmos vth0='0.1*2' tox='1n'\n"
                       ".model nloc nmos vth0='0.1*3+k' tox=1n\n"
                       ".subckt inner d\nM1 d d 0 0 nloc l=30n w=100n\n.ends\n"
                       "X1 a inner\n"
                       ".ends\n"
                       "Xa 1 outer k=1\nXb 2 outer k=2\nXc 3 outer k=1\n");
    TextReader reader(built->netlist);
    EXPECT_EQ(reader.of("inner"), (Cells{{"M1=1.300000 ", 2}, {"M1=2.300000 ", 1}}));
}

// A card in an `.if` branch of a subckt
TEST(Cells, ACardOfABranch) {
    auto built = build(".subckt cell d k=1 fast=0\n"
                       ".if (fast==1)\n.model n nmos vth0='0.5*k'\n"
                       ".else\n.model n nmos vth0='0.25*k'\n.endif\n"
                       "M1 d d 0 0 n l=30n w=100n\n"
                       ".ends\n"
                       "X1 1 cell\nX2 1 cell fast=1\nX3 1 cell k=2\nX4 1 cell\n");
    TextReader reader(built->netlist);
    EXPECT_EQ(reader.of("cell"), (Cells{{"M1=0.250000 ", 2}, {"M1=0.500000 ", 2}}));
}

// A text that reads its own name reads it above the instance: the default of
// `leaf` does not hide the `k` of `mid`, also when the text is in a branch.
TEST(Cells, AParameterOfABranchThatReadsItsOwnName) {
    auto built = build(".option parhier=local\n.param double=1\n"
                       ".subckt leaf a k=1\n"
                       ".if (double==1)\n.param k='k*2'\n.endif\n"
                       "R1 a 0 k\n.ends\n"
                       ".subckt mid a k=1\nX1 a leaf\n.ends\n"
                       "X1 1 mid k=3\nX2 1 mid k=4\nX3 1 mid k=3\n");
    TextReader reader(built->netlist);
    EXPECT_EQ(reader.of("leaf"), (Cells{{"R1=6.000000 ", 2}, {"R1=8.000000 ", 1}}));
}

// The walk stops below kMaxHierarchyDepth levels, so an instance far down is
// not the same as an equal one near the top.
TEST(Cells, AnInstanceTooDeepIsAnother) {
    std::string text = ".subckt leaf a\nR1 a 0 5\n.ends\n";
    const std::size_t levels = kMaxHierarchyDepth + 5;
    for (std::size_t k = 0; k < levels; ++k) {
        const std::string below = k + 1 == levels ? "leaf" : "s" + std::to_string(k + 1);
        text += ".subckt s" + std::to_string(k) + " a\nX1 a " + below + "\n.ends\n";
    }
    auto built = build(text + "X1 1 s0\nX2 1 s20\n");
    TextReader reader(built->netlist);
    EXPECT_EQ(reader.of("leaf"), (Cells{{"R1=5.000000 ", 1}}));
}

// Two lines in each of 40 levels: 2^40 instances of the last one, each found
// from a few read. A function of the top level reads the top level, so a
// call of it does not hide what an instance depends on.
TEST(Cells, AFunctionOfTheTopLevelIsShared) {
    std::string text = ".param half(x)='x/two' two=2\n";
    for (int k = 0; k < 40; ++k) {
        const std::string below = k == 39 ? "leaf" : "s" + std::to_string(k + 1);
        text += ".subckt s" + std::to_string(k) + " a w=8\nX1 a " + below +
                " w='half(w)*2'\nX2 a " + below + " w=w\n.ends\n";
    }
    text += ".subckt leaf a w=1\nR1 a 0 'half(w)'\n.ends\nX1 1 s0\n";
    auto built = build(text);
    TextReader reader(built->netlist);
    EXPECT_EQ(reader.of("leaf"), (Cells{{"R1=4.000000 ", Count{1} << 40}}));
    EXPECT_LT(reader.levels_read, 200u);
}

// Without sharing, each instance is a cell of its own.
TEST(Cells, EachInstanceACell) {
    auto built = build(".subckt r1k a b r=1k\nR1 a b r\n.ends\nX1 1 0 r1k\nX2 1 0 r1k\n");
    TextReader reader(built->netlist, false);
    EXPECT_EQ(reader.cells(), 3u);
    EXPECT_EQ(reader.of("r1k"), (Cells{{"R1=1000.000000 ", 2}}));
}

// The definitions that an instance path can re-enter (hier/reentrant.h)
TEST(Reentrant, ACycleAndWhatLeadsToIt) {
    std::string text = ".subckt a p\nx1 p b\n.ends\n.subckt b p\nx1 p a\n.ends\n"
                       ".subckt above p\nr1 p 0 1\nx1 p leaf\nx2 p A\n.ends\n"
                       ".subckt leaf p\nr1 p 0 1\n.ends\n"
                       ".subckt own p\nx1 p own\n.ends\n"
                       // a nested `leaf2` calls `other`, so each `leaf2` leads there
                       ".subckt other p\n.subckt leaf2 p\nx1 p other\n.ends\nx1 p leaf2\n.ends\n"
                       ".subckt leaf2 p\nr1 p 0 1\n.ends\n"
                       ".subckt missing p\nx1 p nowhere\n.ends\n";
    // a chain of calls is searched with no recursion
    const int n = 50000;
    for (int k = 0; k < n; ++k) {
        text +=
            ".subckt c" + std::to_string(k) + " p\nx1 p c" + std::to_string(k + 1) + "\n.ends\n";
    }
    const auto built = build(text);
    Reentrant reentrant(built->netlist);
    std::string found;
    for (const SubcktDef& def : built->netlist.top.subckts) {
        if (reentrant.holds(def)) found += std::string(def.name()) + " ";
    }
    EXPECT_EQ(found, "a b above own other leaf2 ");
}
