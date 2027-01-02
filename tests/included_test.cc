// A DSPF that the deck includes: the text that the parser reads and its
// line map, and the answers that read the file again. The answers on the
// decks of the repository with a DSPF are checked by expected.py.
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

#include "dspf/read.h"
#include "query/element_info.h"
#include "query/net_info.h"
#include "query/session.h"
#include "query/subckts.h"
#include "temp_folder.h"

namespace {

using namespace spice::query;
namespace dspf = spice::dspf;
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

    std::unique_ptr<Session> session() const {
        LoadOptions options;
        options.path = (folder.path() / "main.sp").string();
        LoadError error;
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

} // namespace

// The line of the file of each line that the parser reads, and the lines of a
// block that are devices. (tests/dspf_test.cc has the text and the sums.)
TEST(IncludedDspf, LinesOfTheParser) {
    const TempDeck deck("*|DSPF 1.0\n.SUBCKT t A B\n*|NET A 1e-15\n*|P (A I 0 0 0)\n"
                        "R1 A A:1 10\n+ $ comment\n*|NET B 2e-15\nR2 B B:1 1\nRX B:1 A 5\n"
                        "* Instance Section\nM1 A B 0 0 n\n.ENDS\n");
    spice::DecodedText text;
    dspf::IncludedRead read;
    string error;
    ASSERT_TRUE(dspf::read_included(deck.dspf_path(), text, read, error));
    // `RX` touches the net `A` in the block of `B`: a device
    EXPECT_EQ(text.text, "*|DSPF 1.0\n.SUBCKT t A B\n*|NET A 1e-15\n*|P (A I 0 0 0)\nRX B:1 A 5\n"
                         "* Instance Section\nM1 A B 0 0 n\n.ENDS\n");
    const std::uint32_t lines[] = {1, 2, 3, 4, 9, 10, 11, 12};
    for (std::uint32_t k = 0; k < 8; ++k) EXPECT_EQ(read.lines.file_line(k + 1), lines[k]);
    EXPECT_EQ(read.stray.count, 1u);
    EXPECT_EQ(read.stray.first_line, 9u);
    EXPECT_EQ(read.blocks.size(), 2u);
}

// The physical view of a net lists the pins of its parasitic lines; the
// logical view has none of them.
TEST(IncludedDspf, PhysicalView) {
    const TempDeck deck(chain_dspf(kChain));
    const auto session = deck.session();
    const Session& db = *session;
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

// A parasitic line by its element name, far into its block: its line, its
// value on its `+` line, and the close names of a name it does not have
TEST(IncludedDspf, ReadsByName) {
    const TempDeck deck(chain_dspf(kChain));
    const auto session = deck.session();
    ElementInfo info;
    QueryError error;
    ASSERT_TRUE(element_info(*session, "x1.r" + std::to_string(kChain - 1), info, error));
    EXPECT_EQ(info.loc.line, 6 + 3 * (kChain - 1));
    ASSERT_EQ(info.pins.size(), 2u);
    EXPECT_EQ(info.pins[1].net, "A:" + std::to_string(kChain));
    ASSERT_EQ(info.params.size(), 1u);
    EXPECT_EQ(info.params[0].text, "1.5");
    EXPECT_FALSE(element_info(*session, "x1.r" + std::to_string(kChain), info, error));
    EXPECT_EQ(error.kind, QueryError::Kind::NotFound);
    EXPECT_FALSE(error.suggestions.empty());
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
    // where a path must be an instance
    NetInfo net;
    EXPECT_FALSE(net_info(*session, "X1.R3", "a", NetView::Logical, Page(), net, error));
    EXPECT_EQ(error.message.rfind("`x1.r3` is a resistor, not a subckt instance", 0), 0u)
        << error.message;
    EXPECT_FALSE(element_info(*session, "x1.r9", info, error));
    EXPECT_EQ(error.kind, QueryError::Kind::NotFound);
    EXPECT_EQ(error.suggestions.size(), 4u);
}

// The text of a definition from a DSPF is that of the file, with the
// parasitic lines that the parser did not read.
TEST(IncludedDspf, TextOfADefinition) {
    const TempDeck deck(chain_dspf(4));
    LoadOptions options;
    options.path = (deck.folder.path() / "main.sp").string();
    LoadError failed;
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

// An older text is read in its place, as in that of each other file
TEST(IncludedDspf, AnOlderText) {
    const TempDeck deck(chain_dspf(4));
    const string older = deck.folder.write("older.txt", chain_dspf(2)).string();
    LoadOptions options;
    options.path = deck.folder.file("main.sp");
    options.stand_ins = {{deck.dspf_path(), older}};
    LoadError error;
    const auto session = Session::load(options, error);
    ASSERT_NE(session, nullptr);
    const auto resistors = session->with_dspf([](const dspf::DspfFiles& files) {
        return files.included_files().front().read->blocks.front().net.r.count;
    });
    EXPECT_EQ(resistors, 2u);
}

// A read after the file changed is an error that says so; a file that is
// gone changed. The net answers read the parasitic lines once, at their
// first question: what that read kept still answers.
TEST(IncludedDspf, AFileThatChanged) {
    const TempDeck deck(chain_dspf(4));
    const auto read = deck.session();
    const auto unread = deck.session();
    const auto gone = deck.session();
    NetInfo info;
    QueryError error;
    EXPECT_TRUE(net_info(*read, "x1", "a", NetView::Physical, Page{}, info, error));

    // the lines read before the edit answer no more: the answer does not
    // depend on which net was asked first
    deck.write_dspf(chain_dspf(5));
    for (const Session* session : {read.get(), unread.get()}) {
        EXPECT_FALSE(net_info(*session, "x1", "a", NetView::Physical, Page{}, info, error));
        EXPECT_EQ(error.kind, QueryError::Kind::SourceChanged);
        EXPECT_NE(error.message.find("changed since the load"), string::npos);
        ElementInfo element;
        EXPECT_FALSE(element_info(*session, "x1.r3", element, error));
        EXPECT_EQ(error.kind, QueryError::Kind::SourceChanged);
    }

    std::filesystem::remove(deck.dspf_path());
    for (const Session* session : {read.get(), gone.get()}) {
        EXPECT_FALSE(net_info(*session, "x1", "a", NetView::Physical, Page{}, info, error));
        EXPECT_EQ(error.kind, QueryError::Kind::SourceChanged);
    }
}
