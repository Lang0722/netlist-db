// What a name means in a netlist (view/name_reader.h): a designer, a model and another tool name
// one thing in many ways.
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "agent_kit.h"
#include "view/name_reader.h"

using namespace agent_kit;
using spice::view::Named;
using spice::view::NameReader;
using std::string;

namespace {

// `X1: element M3`, `X1: net gate`, `X1 (cell inv)` for a level; empty: nothing has this name
string place_of(const Named& found) {
    const string at = found.at.empty() ? "top" : found.at;
    if (found.what == Named::What::Element) return at + ": element " + found.name;
    if (found.what == Named::What::Net) return at + ": net " + found.name;
    return at + (found.cell.empty() ? "" : " (cell " + found.cell + ")");
}
string meaning(Desk& desk, const string& name, const Texts& here = {""}) {
    Named found;
    return NameReader(desk.netlist().navigator()).read(name, here, found) ? place_of(found) : "";
}

struct Case {
    string name, meaning;
};
void expect_all(Desk& desk, const Texts& here, const std::vector<Case>& cases) {
    for (const Case& one : cases) EXPECT_EQ(meaning(desk, one.name, here), one.meaning) << one.name;
}

} // namespace

TEST(AgentNames, PathsNetsAndCells) {
    Desk desk(example());
    expect_all(desk, {""},
               {{"XLDO", "top: element XLDO"},
                {"xldo.xamp", "XLDO: element XAMP"},
                {"XLDO.XAMP.MN0", "XLDO.XAMP: element MN0"},
                {"XLDO.gate", "XLDO: net gate"},
                {"v(xldo.gate)", "XLDO: net gate"},
                {"I(XLDO.MPASS)", "XLDO: element MPASS"},
                {"`XLDO.gate`", "XLDO: net gate"},
                {" vcore ", "top: net vcore"},
                {"gnd!", "top: net 0"},
                {"GND", "top: net 0"},
                {"error_amp", "XLDO.XAMP (cell error_amp)"},
                {"INV", "XOSC.XI2 (cell inv)"},
                {"", "top"},
                {"ldo.sp", "top"}, // (the name of the file)
                {"MN0", ""},
                {"XLDO.nix", ""},
                {"nix", ""}});
    // in the level that is open, or in the first of several that has it; and from the top as well
    expect_all(desk, {"XLDO.XAMP"},
               {{"MN0", "XLDO.XAMP: element MN0"},
                {"tail", "XLDO.XAMP: net tail"},
                {"XPDB.MP", "XLDO.XAMP.XPDB: element MP"},
                {"XOSC", "XOSC (cell ring_osc)"}, // (the level with this path)
                {"vcore", "top: net vcore"}});
    expect_all(desk, {"XDIV", "XLDO.XAMP", ""},
               {{"MN0", "XLDO.XAMP: element MN0"}, {"XM", "XDIV: element XM"}});
}

// `VREF vref 0`: the one that is spelled so is meant, unless a net is wanted
TEST(AgentNames, ASourceThatIsCalledAsItsNet) {
    Desk desk(example());
    expect_all(
        desk, {""},
        {{"VREF", "top: element VREF"}, {"vref", "top: net vref"}, {"Vref", "top: element VREF"}});
    Named found;
    EXPECT_TRUE(NameReader(desk.netlist().navigator(), true).read("VREF", {""}, found));
    EXPECT_EQ(place_of(found), "top: net vref");
}

TEST(AgentNames, AsTheSchematicInVirtuosoHasThem) {
    // (as in most designs: M1 is not the only name that begins so, and there is an I0 in more than
    // one cell)
    const Written deck(replaced(read_file(virtuoso()), "mm8 outp",
                                "mm10 net4 clk vdd! vdd! pch l=30e-9 w=1e-6 m=1\n"
                                "xi0 net3 net4 inv\nmm8 outp"));
    Desk desk(deck.path);
    for (const Texts& here : {Texts{""}, Texts{"xi1<1>"}}) { // (from the top, wherever one is)
        expect_all(desk, here,
                   {{"/I0/M1", "xi0: element mm1"},
                    {"I0.M1", "xi0: element mm1"},
                    {"xi0/M1", "xi0: element mm1"},
                    {"/I0/M10", "xi0: element mm10"},
                    {"/I0/I0/M1", "xi0.xi0: element mm1"},
                    {"/I1<1>", "top: element xi1<1>"},
                    {"/I0/net3", "xi0: net net3"},
                    {"/net10", "top: net net10"},
                    {"I0", "top: element xi0"},
                    {"/I0/M99", ""}});
    }
    expect_all(desk, {"xi0"}, {{"M7", "xi0: element mm7"}, {"I0", "xi0: element xi0"}});
}

// (if it means one place only)
TEST(AgentNames, OneThatComesFromATestbenchAroundTheNetlist) {
    Desk desk(example());
    expect_all(desk, {""},
               {{"XTB.XDUT.XLDO.XAMP.MPD2", "XLDO.XAMP: element MPD2"},
                {"xtb.xdut.xosc.xi3.mn", "XOSC.XI3: element MN"},
                {"XTB.XDUT.MN", ""}});
}

TEST(AgentNames, ACellThatIsCalledAsTheTopLevel) {
    const Written deck(".subckt TOP a b\nr1 a b 1k\n.ends\nx1 1 0 TOP\nx2 1 0 gone w=1u\n"
                       "v1 1 0 1\n.end\n"),
        other("r1 top 0 1k\nv1 top 0 1\n.end\n");
    Desk desk(deck.path), plain(other.path);
    EXPECT_TRUE(
        starts_with(desk.say("level", R"({"path": "top"})"), "x1 is an instance of the cell TOP "));
    EXPECT_TRUE(
        starts_with(desk.say("level", R"({"path": "the top level"})"), "The top level of "));
    // (nothing else has this name, and a net is no level)
    EXPECT_TRUE(starts_with(plain.say("level", R"({"path": "Top"})"), "The top level of "));
    EXPECT_EQ(desk.refuse("level", R"({"path": "x2"})"),
              "x2 is an instance of gone, and the netlist does not have this cell.");
}

TEST(AgentNames, WithoutATopLevelTheTopCellsAreWhatIsThere) {
    Desk desk(repo("tests/decks/async_sync_dff.cdl"));
    const Json top = json_of(desk.netlist().navigator().children("", 100));
    ASSERT_GE(top["elements"].elements().size(), 1u);
    const string cell = string_of(top["elements"][0]["name"]);
    EXPECT_EQ(meaning(desk, cell), "top: element " + cell);
    EXPECT_TRUE(
        starts_with(desk.say("level", "{\"path\": \"" + cell + "\"}"), "The top cell " + cell));
}

// What a word of a text can be: any word is the name of some net, so only elements and cells count
TEST(AgentNames, AWordThatIsAnElementOrACell) {
    Desk desk(example());
    NameReader reader(desk.netlist().navigator());
    EXPECT_TRUE(reader.is_element_or_cell("mpass", {"XLDO"}));
    EXPECT_TRUE(reader.is_element_or_cell("LATCH", {""}));
    EXPECT_FALSE(reader.is_element_or_cell("gate", {"XLDO"}));
    EXPECT_FALSE(reader.is_element_or_cell("MPASS", {"", "XOSC"}));
}

// A word with a wrong letter in it
TEST(AgentNames, AMistypedNameGetsTheClosestOnes) {
    Desk desk(example());
    const auto refused = [&](const string& tool, const string& argument, const string& name) {
        string text = desk.refuse(tool, "{\"" + argument + "\": \"" + name + "\"}");
        const string start = "Nothing in the netlist is called " + name;
        EXPECT_TRUE(starts_with(text, start)) << text;
        return text.substr(std::min(text.size(), start.size()));
    };
    EXPECT_EQ(refused("level", "path", "eror_amp"), ". Similar names: cell error_amp");
    EXPECT_EQ(refused("level", "path", "XLDO.XAMQ"), ". Similar names: XLDO.XAMP");
    EXPECT_EQ(refused("net", "net", "XLDO.gatte"), ". Similar names: XLDO.gate");
    EXPECT_EQ(refused("net", "net", "vreff"), ". Similar names: vref"); // (and not the source VREF)
    // in a path, the first one that is wrong
    EXPECT_EQ(refused("values", "path", "/XLDO/XAM/MN0"), ": XLDO has no XAM. "
                                                          "Similar names: XLDO.XAMP");
    EXPECT_EQ(refused("trace", "net", "XLDA.gate"), ": the top level has no XLDA. "
                                                    "Similar names: XLDO");
    EXPECT_TRUE(starts_with(refused("net", "net", "XLDO.MPASS.g"),
                            ": XLDO.MPASS is a device and no level. Similar names: "));
    desk.level = "XLDO";
    EXPECT_EQ(refused("level", "path", "XAM.MN0"), ": XLDO has no XAM. Similar names: XLDO.XAMP");
    EXPECT_EQ(refused("net", "net", "gatte"), ". Similar names: XLDO.gate");
}

TEST(AgentNames, AMistypedNameInASearchGetsTheClosestOnes) {
    Desk desk(example());
    EXPECT_TRUE(starts_with(desk.say("find", R"({"text": "eror_amp"})"),
                            "Nothing has a name like eror_amp. Similar names: cell error_amp. "));
    EXPECT_PARTS(desk.say("devices", R"({"where": "net=vreff"})"),
                 "call one of their nets so. Similar names: vref)");
}

TEST(AgentNames, AMistypedCellOfANetlistWithoutATopLevel) {
    Desk desk(Written(".subckt nand2 a b y\nr1 a b 1k\nr2 b y 1k\n.ends\n"
                      ".subckt nor2 a b y\nr1 a y 1k\n.ends\n")
                  .path);
    EXPECT_EQ(desk.refuse("level", R"({"path": "nandd2"})"),
              "Nothing in the netlist is called nandd2. Similar names: cell nand2");
    EXPECT_EQ(desk.refuse("net", R"({"net": "nandd2.a"})"),
              "Nothing in the netlist is called nandd2.a: there is no top cell nandd2. "
              "Similar names: nand2");
}

TEST(AgentNames, WhenThereIsNoneTheAnswerHasNamesThatAreLikeIt) {
    Desk desk(example());
    // (first what has just this name in another level)
    EXPECT_PARTS(desk.refuse("level", R"({"path": "XLDO.mp"})"),
                 "Nothing in the netlist is called XLDO.mp. Similar names: XOSC.XI2.MP, XLDO.");
    EXPECT_PARTS(desk.refuse("net", R"({"net": "XLDO.pd_n"})"),
                 "Nothing in the netlist is called XLDO.pd_n. Similar names: XLDO.XAMP.pd_n");
    EXPECT_EQ(desk.refuse("level", R"({"path": "XLDO.R1"})"),
              "XLDO.R1 is a device: there is nothing in it.");
    EXPECT_EQ(desk.refuse("level", R"({"path": "vcore"})"),
              "vcore is a net. circuit_net tells what is on it.");
    EXPECT_EQ(desk.refuse("net", R"({"net": "MN0", "path": "XLDO.XAMP"})"),
              "MN0 is an element, not a net.");
    EXPECT_EQ(desk.refuse("net", R"({"net": "error_amp"})"),
              "error_amp is a cell or a level, not a net.");
}
