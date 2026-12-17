// A DSPF that the deck includes: the text that the parser reads and its
// line map, and the answers that read the file again. The answers on the
// decks of the repository with a DSPF are checked by answers.py.
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "dspf/read.h"
#include "query/element_info.h"
#include "query/old/defs.h"
#include "query/old/dspf/reread.h"
#include "query/old/load.h"
#include "query/old/nets/net_info.h"
#include "query/session.h"
#include "query/subckts.h"
#include "temp_folder.h"

namespace {

using namespace spice::query;
using namespace spice::query::old;
using spice::NameSet;
using std::string;

// A deck `main.sp` that includes `big.dspf`, in the folder of the test
struct TempDeck {
    TempFolder folder;

    explicit TempDeck(const string& dspf) {
        write_dspf(dspf);
        folder.write("main.sp", "* t\n.include 'big.dspf'\nx1 a 0 big\n.end\n");
    }

    string dspf_path() const { return (folder.path() / "big.dspf").string(); }
    void write_dspf(const string& text) const { folder.write("big.dspf", text); }

    Database load() const {
        old::LoadOptions options;
        options.path = (folder.path() / "main.sp").string();
        Database db;
        old::LoadError error;
        EXPECT_TRUE(spice::query::old::load(options, db, error));
        return db;
    }

    std::unique_ptr<Session> session() const {
        spice::query::LoadOptions options;
        options.path = (folder.path() / "main.sp").string();
        spice::query::LoadError error;
        std::unique_ptr<Session> loaded = Session::load(options, error);
        EXPECT_NE(loaded, nullptr);
        return loaded;
    }
};

// A DSPF of one net `A` whose block is a chain of `n` parasitic
// resistors, each with a `+` line and a comment after it: `R0` from `A`
// to `A:1`, `R1` from `A:1` to `A:2`, ...
string chain_dspf(std::size_t n) {
    string dspf =
        "*|DSPF 1.5\n*|GROUND_NET VSS\n.SUBCKT big A VSS\n*|NET A 1e-15\n*|P (A I 0 0 0)\n";
    for (std::size_t k = 0; k < n; ++k) {
        const string from = k == 0 ? "A" : "A:" + std::to_string(k);
        dspf += "R" + std::to_string(k) + " " + from + " A:" + std::to_string(k + 1);
        dspf += "\n+ 1.5\n* a comment\n";
    }
    return dspf + ".ENDS\n";
}

const std::size_t kChain = 2000;

const char* const kTwoBlocks =
    "*|DSPF 1.0\n.SUBCKT t A B\n*|NET A 1e-15\n*|P (A I 0 0 0)\nR1 A A:1 10\n+ $ comment\n"
    "C1 A:1 0 1f\n*|NET B 2e-15\n*|P (B I 0 0 0)\nR2 B B:1 1\nR3 B:1 B:2 2\nRX B:2 A 5\n"
    "C2 B:2 0 1f\n* Instance Section\nM1 A B 0 0 n\n.ENDS\n";

} // namespace

// The text that the parser reads, the line of the file of each of its
// lines, and what is held of a block.
TEST(IncludedDspf, TextForTheParser) {
    const TempDeck deck(kTwoBlocks);
    spice::DecodedText text;
    dspf::IncludedRead read;
    string error;
    ASSERT_TRUE(dspf::read_included(deck.dspf_path(), text, read, error, std::size_t{1} << 20));
    // the records of the first block follow a line that the parser reads;
    // `RX` touches the net `A`: a device
    EXPECT_EQ(text.text, "*|DSPF 1.0\n.SUBCKT t A B\n*|NET A 1e-15\n*|P (A I 0 0 0)\nRX B:2 A 5\n"
                         "* Instance Section\nM1 A B 0 0 n\n.ENDS\n");
    const std::uint32_t lines[] = {1, 2, 3, 4, 12, 14, 15, 16};
    for (std::uint32_t k = 0; k < 8; ++k) EXPECT_EQ(read.lines.file_line(k + 1), lines[k]);
    EXPECT_EQ(read.stray.count, 1u);
    EXPECT_EQ(read.stray.first_line, 12u);
    ASSERT_EQ(read.blocks.size(), 2u);
    const dspf::DspfNet& b = read.blocks[1].net;
    EXPECT_EQ(b.r.count, 2u);
    EXPECT_EQ(b.r.sum, 3.0);
    EXPECT_EQ(b.c.count, 1u);
    EXPECT_FALSE(b.unchecked);
}

// A block over the limit is counted with no connectivity check, and not held.
TEST(IncludedDspf, ABlockTooLarge) {
    const TempDeck deck(kTwoBlocks);
    spice::DecodedText text;
    dspf::IncludedRead read;
    string error;
    ASSERT_TRUE(dspf::read_included(deck.dspf_path(), text, read, error, 8));
    ASSERT_EQ(read.blocks.size(), 2u);
    const dspf::DspfNet& b = read.blocks[1].net;
    EXPECT_EQ(b.r.count, 2u);
    EXPECT_EQ(b.c.count, 1u);
    EXPECT_TRUE(b.unchecked);
    EXPECT_EQ(text.text.find("R3 "), string::npos);
    EXPECT_NE(text.text.find("RX B:2 A 5"), string::npos);
}

// The physical view of a net lists the pins of its parasitic lines; the
// logical view has none of them.
TEST(IncludedDspf, PhysicalView) {
    const TempDeck deck(chain_dspf(kChain));
    const Database db = deck.load();
    Page page;
    page.limit = 1;
    NetInfo info;
    QueryError error;
    EXPECT_TRUE(net_info(db, "x1", "a", NetView::Physical, page, info, error));
    // each resistor has its two pins on the net
    EXPECT_EQ(info.total, 2 * kChain);
    ASSERT_EQ(info.connections.items.size(), 1u);
    EXPECT_EQ(info.connections.items[0].element, "R0");
    EXPECT_EQ(info.connections.items[0].node, "A");
    EXPECT_TRUE(info.connections.has_next);
    EXPECT_TRUE(info.has_parasitics);
    EXPECT_EQ(info.parasitics.r_count, kChain);

    EXPECT_TRUE(net_info(db, "x1", "a", NetView::Logical, page, info, error));
    EXPECT_EQ(info.total, 0u);
    EXPECT_EQ(info.caveats.size(), 1u);
    // a node of the block is the net of the block
    EXPECT_TRUE(net_info(db, "x1", "a:7", NetView::Logical, page, info, error));
    EXPECT_EQ(info.net, "A");
    EXPECT_EQ(info.caveats.size(), 2u);
    EXPECT_FALSE(net_info(db, "x1", "a:999999", NetView::Logical, page, info, error));
    EXPECT_EQ(error.kind, QueryError::Kind::NotFound);
}

// The parasitic pins on a set of nodes, what the parasitic lines say of
// a node, and a parasitic line by its element name.
TEST(IncludedDspf, ReadsByNodeAndName) {
    const TempDeck deck(chain_dspf(kChain));
    const Database db = deck.load();
    const DefId def = find_def(db, "big").def;
    QueryError error;

    NameSet nodes;
    for (std::size_t k = 1; k <= kChain; ++k) nodes.add("a:" + std::to_string(k));
    std::vector<dspf::ParasiticPin> pins;
    EXPECT_TRUE(dspf::parasitic_pins(db, def, nodes, pins, error));
    // every pin but the first one of `R0`, which is on `A`
    ASSERT_EQ(pins.size(), 2 * kChain - 1);
    EXPECT_EQ(pins[0].element, "R0");
    EXPECT_EQ(pins[0].pin, 1u);
    EXPECT_EQ(pins[0].node, "A:1");
    EXPECT_EQ(pins[0].line, 6u);
    EXPECT_EQ(pins[1].line, 9u);

    const string last = "A:" + std::to_string(kChain);
    dspf::NodeFacts facts;
    EXPECT_TRUE(dspf::node_facts(db, def, "a:" + std::to_string(kChain), facts, error));
    EXPECT_TRUE(facts.has_block);
    EXPECT_EQ(facts.block, 0u);
    EXPECT_TRUE(facts.touched);
    EXPECT_EQ(facts.spelled, last);
    EXPECT_TRUE(dspf::node_facts(db, def, "nowhere", facts, error));
    EXPECT_FALSE(facts.has_block);
    EXPECT_FALSE(facts.touched);
    EXPECT_TRUE(facts.spelled.empty());

    dspf::NamedLine named;
    EXPECT_TRUE(dspf::parasitic_named(db, def, "r" + std::to_string(kChain - 1), named, error));
    EXPECT_NE(named.dspf, nullptr);
    EXPECT_EQ(named.line, 6 + 3 * (kChain - 1));
    EXPECT_NE(named.statement.find(last), string::npos);
    EXPECT_NE(named.statement.find("1.5"), string::npos);
    EXPECT_TRUE(dspf::parasitic_named(db, def, "r" + std::to_string(kChain), named, error));
    EXPECT_EQ(named.dspf, nullptr);
    EXPECT_FALSE(named.close.empty());
}

// A parasitic line is an element of its definition: its path names it,
// and no path goes on below it.
TEST(IncludedDspf, AParasiticElement) {
    const TempDeck deck(chain_dspf(4));
    const auto session = deck.session();
    ElementInfo info;
    QueryError error;
    ASSERT_TRUE(element_info(*session, "x1.r3", info, error));
    EXPECT_EQ(info.kind, "resistor");
    EXPECT_EQ(info.def, "big");
    EXPECT_EQ(info.loc.line, 15u);
    ASSERT_EQ(info.pins.size(), 2u);
    EXPECT_EQ(info.pins[0].net, "A:3");
    EXPECT_EQ(info.pins[1].net, "A:4");
    ASSERT_EQ(info.params.size(), 1u);
    EXPECT_EQ(info.params[0].name, "r");
    EXPECT_EQ(info.params[0].text, "1.5");
    // the same element again: it is kept, not read again
    EXPECT_TRUE(element_info(*session, "X1.R3", info, error));
    EXPECT_EQ(info.path, "x1.r3");

    EXPECT_FALSE(element_info(*session, "x1.r3.m1", info, error));
    EXPECT_EQ(error.kind, QueryError::Kind::BadArgument);
    EXPECT_NE(error.message.find("is a resistor, not a subckt instance"), string::npos);
    EXPECT_FALSE(element_info(*session, "x1.r9", info, error));
    EXPECT_EQ(error.kind, QueryError::Kind::NotFound);
    EXPECT_EQ(error.suggestions.size(), 4u);
}

// The text of a definition from a DSPF is that of the file, with the
// parasitic lines that the parser did not read.
TEST(IncludedDspf, TextOfADefinition) {
    const TempDeck deck(chain_dspf(4));
    spice::query::LoadOptions options;
    options.path = (deck.folder.path() / "main.sp").string();
    spice::query::LoadError failed;
    const auto session = Session::load(options, failed);
    ASSERT_NE(session, nullptr);
    Page page;
    page.limit = 3;
    page.has_cursor = true;
    page.cursor = "3";
    SubcktText text;
    QueryError error;
    EXPECT_TRUE(subckt_text(*session, "big", page, text, error));
    // lines 3 to 18 of the file: the page starts at line 6
    EXPECT_EQ(text.loc.line, 3u);
    EXPECT_EQ(text.first_line, 6u);
    EXPECT_EQ(text.lines.total, 16u);
    ASSERT_EQ(text.lines.items.size(), 3u);
    EXPECT_EQ(text.lines.items[0], "R0 A A:1");
    EXPECT_EQ(text.lines.items[1], "+ 1.5");
    EXPECT_EQ(text.lines.items[2], "* a comment");
}

// A read after the file changed is an error that says so; a file that is
// gone changed.
TEST(IncludedDspf, AFileThatChanged) {
    const TempDeck deck(chain_dspf(4));
    const Database db = deck.load();
    const auto session = deck.session();
    NetInfo info;
    QueryError error;
    EXPECT_TRUE(net_info(db, "x1", "a", NetView::Physical, Page{}, info, error));

    deck.write_dspf(chain_dspf(5));
    EXPECT_FALSE(net_info(db, "x1", "a", NetView::Physical, Page{}, info, error));
    EXPECT_EQ(error.kind, QueryError::Kind::SourceChanged);
    EXPECT_NE(error.message.find("changed since the load"), string::npos);
    ElementInfo element;
    EXPECT_FALSE(element_info(*session, "x1.r3", element, error));
    EXPECT_EQ(error.kind, QueryError::Kind::SourceChanged);

    std::filesystem::remove(deck.dspf_path());
    EXPECT_FALSE(net_info(db, "x1", "a", NetView::Physical, Page{}, info, error));
    EXPECT_EQ(error.kind, QueryError::Kind::SourceChanged);
}
