// The netlists that an agent names by their files (agent/netlists.h): each is read once, and again
// when one of its files has changed.
#include "agent/netlists.h"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <string>

#include "agent_kit.h"

using namespace agent_kit;
using spice::agent::Answer;
using spice::agent::Netlists;
using spice::agent::Reading;
using std::string;

namespace {

// An agent in a folder, and the netlists that it names
class Folder {
  public:
    // Writes a file as if that had been done so many seconds ago
    string write(const string& name, const string& text, int seconds_ago = 100) {
        const std::filesystem::path file = folder_.write(name, text);
        std::filesystem::last_write_time(file, now_ - std::chrono::seconds(seconds_ago));
        return file.string();
    }
    string file(const string& name) const { return folder_.file(name); }

    Answer ask(const string& file, const string& tool, const string& given) {
        return netlists.call(*spice::agent::tool_named("circuit_" + tool), folder_.file(file),
                             folder_.path().string(), json_of(given));
    }
    string say(const string& file, const string& tool, const string& given = "{}") {
        const Answer answer = ask(file, tool, given);
        EXPECT_FALSE(answer.is_error) << answer.text;
        return answer.text;
    }
    Reading reading(const string& name) const {
        Reading how;
        how.file = folder_.file(name);
        return how;
    }

    Netlists netlists;

  private:
    TempFolder folder_;
    const std::filesystem::file_time_type now_ = std::filesystem::file_time_type::clock::now();
};

constexpr const char* kR1 = R"({"path":"r1","names":["r"]})";

string resistor(const string& value) { return "* deck\nr1 a 0 " + value + "\nv1 a 0 1\n.end\n"; }

} // namespace

TEST(AgentNetlists, ReadAgainWhenOneOfItsFilesHasChanged) {
    Folder at;
    at.write("deck.sp", "* deck\n.include 'sub/cells.inc'\nx1 a 0 load\nv1 a 0 1\n.end\n");
    at.write("sub/cells.inc", ".subckt load a b\nr1 a b 1k\n.ends\n");
    const string tool = "text", given = R"({"path":"x1"})";
    const string was = at.say("deck.sp", tool, given);
    EXPECT_PARTS(was, "r1 a b 1k");
    EXPECT_EQ(at.say("deck.sp", tool, given), was);
    at.write("sub/cells.inc", ".subckt load a b\nr1 a b 2k\n.ends\n", 50);
    const string now = at.say("deck.sp", tool, given);
    EXPECT_TRUE(starts_with(now, "(The files of deck.sp have changed since the last question: this "
                                 "is about the new ones.)\nsub/cells.inc:1 to 3\n"))
        << now;
    EXPECT_PARTS(now, "r1 a b 2k");
    EXPECT_TRUE(starts_with(at.say("deck.sp", tool, given), "sub/cells.inc:1 to 3\n"));
}

// A disk can tell the time of a file in whole seconds: then a file that was written again at once
// looks as before
TEST(AgentNetlists, AFileThatWasWrittenJustNowIsReadAgain) {
    Folder at;
    const string file = at.write("deck.sp", resistor("1k"), 0);
    const auto time = std::filesystem::last_write_time(file);
    EXPECT_PARTS(at.say("deck.sp", "values", kR1), "r=1k");
    at.write("deck.sp", resistor("2k"));
    std::filesystem::last_write_time(file, time);
    EXPECT_PARTS(at.say("deck.sp", "values", kR1), "r=2k");
}

TEST(AgentNetlists, AMissingFileCanCome) {
    Folder at;
    at.write("deck.sp",
             "* deck\n.include 'late.inc'\n.option sim_dspf='net.spf'\nx1 a 0 load\nv1 a 0 1\n");
    const string without = at.say("deck.sp", "checks");
    EXPECT_PARTS(without, "The file late.inc is missing");
    EXPECT_EQ(at.say("deck.sp", "checks"), without);
    at.write("late.inc", ".subckt load a b\nr1 a b 1k\n.ends\n", 50);
    EXPECT_PARTS(at.say("deck.sp", "level", R"({"path":"x1"})"), "have changed since",
                 "\n2 r1 a b r=1k");
}

// The files have changed when they were written, and not when they are only so new that nobody can
// know it. (The simulator puts the wires of the first DSPF into the netlist. The second one is the
// netlist of the cell, and the parser reads it without its wires)
TEST(AgentNetlists, AnExtractionThatHasChanged) {
    Folder at;
    const string wires = "*|DSPF 1.5\n*|DIVIDER /\n.SUBCKT top a b\n*|NET a 1e-15\nR1 a a:1 10\n"
                         "M1 b a b b nch\n.ENDS\n";
    const string rest = "x1 1 0 top\nv1 1 0 1\n.end\n";
    at.write("beside.sp", "* t\n.option sim_dspf=\"top a.dspf\"\n.subckt top a b\nm1 b a b b nch\n"
                          ".ends\n" +
                              rest);
    at.write("with.sp", "* t\n.include 'a.dspf'\n" + rest);
    at.write("a.dspf", wires);
    std::vector<string> was;
    const auto net = [&](const string& file) { return at.say(file, "net", R"({"net":"1"})"); };
    for (const string file : {"beside.sp", "with.sp"}) {
        was.push_back(net(file));
        EXPECT_PARTS(was.back(),
                     "Its wires in a.dspf, as a of x1: ", "1 resistor with 10 Ohm together");
        EXPECT_EQ(net(file), was.back());
    }
    at.write("a.dspf", replaced(wires, "a:1 10", "a:1 25"), 50);
    for (const string file : {"beside.sp", "with.sp"}) {
        EXPECT_PARTS(net(file), "have changed since", "1 resistor with 25 Ohm together");
    }
}

TEST(AgentNetlists, WhenItCannotBeRead) {
    Folder at;
    const Answer none = at.ask("none.sp", "overview", "{}");
    EXPECT_TRUE(none.is_error);
    EXPECT_PARTS(none.text, at.file("none.sp"));
    at.write("none.sp", resistor("1k"));
    EXPECT_PARTS(at.say("none.sp", "values", kR1), "r=1k");
    std::filesystem::remove(at.file("none.sp"));
    EXPECT_TRUE(at.ask("none.sp", "overview", "{}").is_error);
}

TEST(AgentNetlists, TheListingBesideIt) {
    Folder at;
    at.write("ldo.sp", read_file(example()));
    const string none = "No operating point of a simulation is shown.";
    EXPECT_PARTS(at.say("ldo.sp", "overview"), none);
    at.write("ldo.lis", read_file(example_listing()), 50); // (a simulation has ended)
    EXPECT_PARTS(at.say("ldo.sp", "overview"),
                 "Operating point: " + at.file("ldo.lis") + ", 25 °C");
    EXPECT_PARTS(at.say("ldo.sp", "net", R"({"net":"XLDO.gate"})"), "operating point: 144.33u");
    std::filesystem::remove(at.file("ldo.lis"));
    EXPECT_PARTS(at.say("ldo.sp", "overview"), none);
    // the netlist was changed after the simulation
    at.write("ldo.lis", read_file(example_listing()), 50);
    at.write("ldo.sp", replaced(read_file(example()), "w=50u", "w=60u"), 20);
    EXPECT_PARTS(at.say("ldo.sp", "overview"),
                 "The netlist was changed after this simulation: the values can be those of other");
}

// One that was named, and which of its points
TEST(AgentNetlists, AnotherListing) {
    Folder at;
    at.write("ldo.sp", read_file(example()));
    at.write("ldo.lis", read_file(example_listing()));
    const string listing = read_file(example_listing());
    const std::size_t point = listing.find(" ****** operating point information");
    ASSERT_NE(point, string::npos);
    Reading how = at.reading("ldo.sp");
    how.listing = at.write("runs/hot.lis", listing + replaced(listing.substr(point),
                                                              "temp=  25.000", "temp= 125.000"));
    string fault;
    EXPECT_TRUE(at.netlists.open(how, fault));
    EXPECT_EQ(fault, "");
    EXPECT_PARTS(at.say("ldo.sp", "overview"), how.listing + ", point 1 of 2: run 1, 25 °C");
    how.point = 2;
    EXPECT_TRUE(at.netlists.open(how, fault));
    EXPECT_PARTS(at.say("ldo.sp", "overview"), how.listing + ", point 2 of 2: run 2, 125 °C");
    how.point = 3;
    EXPECT_TRUE(at.netlists.open(how, fault)); // (the netlist itself can be read)
    EXPECT_EQ(fault, how.listing + " is not used. The listing does not have this operating point.");
    how.listing = at.file("ldo.sp");
    how.point = 0;
    EXPECT_TRUE(at.netlists.open(how, fault));
    EXPECT_EQ(fault, how.listing + " is not used. The file has no operating point.");
    EXPECT_PARTS(at.say("ldo.sp", "overview"), "No operating point of a simulation is shown.");
}

TEST(AgentNetlists, AnotherCorner) {
    Folder at;
    at.write("pdk.lib", "* pdk\n.lib tt\n.param rsh=1k\n.endl tt\n.lib ss\n.param rsh=2k\n.endl\n");
    at.write("other.lib", "* other\n.lib tt\n.param c=1p\n.endl\n.lib ss\n.param c=2p\n.endl\n");
    at.write("deck.sp",
             "* deck\n.lib 'pdk.lib' tt\n.lib 'other.lib' tt\nr1 a 0 rsh\nc1 a 0 c\nv1 a 0 1\n");
    const auto values = [&] {
        const string text = at.say("deck.sp", "level", R"({"path":""})");
        return string(contains(text, "r1 a 0 r=1k\n")   ? "1k "
                      : contains(text, "r1 a 0 r=2k\n") ? "2k "
                                                        : "") +
               (contains(text, "c1 a 0 c=1p\n")   ? "1p"
                : contains(text, "c1 a 0 c=2p\n") ? "2p"
                                                  : text);
    };
    EXPECT_EQ(values(), "1k 1p");
    string fault;
    Reading how = at.reading("deck.sp");
    how.sections = {{"", "TT", "ss"}}; // of each library
    EXPECT_TRUE(at.netlists.open(how, fault)) << fault;
    EXPECT_EQ(values(), "2k 2p");
    how.sections = {{"pdk.lib", "tt", "ss"}};
    EXPECT_TRUE(at.netlists.open(how, fault)) << fault;
    EXPECT_EQ(values(), "2k 1p");
    // one that it does not take: then it stays as it was
    how.sections = {{"pdk.lib", "ff", "ss"}};
    EXPECT_FALSE(at.netlists.open(how, fault));
    EXPECT_EQ(fault, "No .lib line of it takes the section ff of pdk.lib. circuit_overview has "
                     "those that it takes.");
    EXPECT_EQ(values(), "2k 1p");
    // (also when it is read again)
    at.write("other.lib", "* other\n.lib tt\n.param c=2p\n.endl\n", 50);
    EXPECT_EQ(values(), "2k 2p");
    how.sections.clear();
    EXPECT_TRUE(at.netlists.open(how, fault)) << fault;
    EXPECT_EQ(values(), "1k 2p");
}

TEST(AgentNetlists, CellsFromOtherFilesAndAFileWithoutATitle) {
    Folder at;
    at.write("deck.sp", "r1 a 0 1k\nx1 a 0 load\nv1 a 0 1\n.end\n");
    Reading how = at.reading("deck.sp");
    how.more = {at.write("cells.sp", ".subckt load a b\nr1 a b 3k\n.ends\n")};
    string fault;
    EXPECT_TRUE(at.netlists.open(how, fault)) << fault;
    EXPECT_PARTS(at.say("deck.sp", "level", R"({"path":"x1"})"), "\n2 r1 a b r=3k");
    EXPECT_TRUE(at.ask("deck.sp", "text", R"({"path":"r1"})").is_error); // (it is the title)
    how.title_line = spice::TitleLine::No;
    EXPECT_TRUE(at.netlists.open(how, fault)) << fault;
    EXPECT_PARTS(at.say("deck.sp", "values", kR1), "r=1k");
}

// Only some are in memory. One that has gone is read again as it was opened
TEST(AgentNetlists, VeryManyOfThem) {
    Folder at;
    at.write("pdk.lib", ".lib tt\n.param rsh=1k\n.endl tt\n.lib ss\n.param rsh=2k\n.endl ss\n");
    for (int k = 0; k < 8; ++k) {
        at.write("d" + std::to_string(k) + ".sp",
                 "* deck\n.lib 'pdk.lib' tt\nr1 a 0 rsh\nv1 a 0 1\n");
    }
    Reading how = at.reading("d0.sp");
    how.sections = {{"", "tt", "ss"}};
    string fault;
    EXPECT_TRUE(at.netlists.open(how, fault)) << fault;
    for (int round = 0; round < 2; ++round) {
        for (int k = 7; k >= 0; --k) {
            EXPECT_PARTS(at.say("d" + std::to_string(k) + ".sp", "values", kR1),
                         k == 0 ? "= 2k" : "= 1k");
        }
    }
}
