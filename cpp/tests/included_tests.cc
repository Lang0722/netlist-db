// Tests of a DSPF that the deck includes: the text that the parser reads
// and its line map, a block over the size that is held, and the answers
// that read the file again: the physical view of a net, the parasitic
// pins on a set of nodes, a node and an element that only parasitic lines
// name, the text of a definition, and a file that changed after the
// load.
//
// The answers on the decks of the repository with a DSPF are compared
// with those of the Rust engine (see answers.py).
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include "check.h"
#include "query/defs.h"
#include "query/dspf/included/read.h"
#include "query/dspf/reread.h"
#include "query/element_info.h"
#include "query/load.h"
#include "query/nets/net_info.h"
#include "query/subckts.h"

namespace {

namespace fs = std::filesystem;
using namespace spice::query;
using std::string;
using std::string_view;

// A deck `main.sp` that includes `big.dspf`, in a temporary folder of the
// test `name` that is removed with it
struct TempDeck {
    fs::path dir;

    TempDeck(const string& name, string_view dspf)
        : dir(fs::temp_directory_path() / ("spice_included_tests_" + name)) {
        fs::remove_all(dir);
        fs::create_directories(dir);
        write_dspf(dspf);
        std::ofstream(dir / "main.sp", std::ios::binary)
            << "* t\n.include 'big.dspf'\nx1 a 0 big\n.end\n";
    }
    ~TempDeck() { fs::remove_all(dir); }

    string dspf_path() const { return (dir / "big.dspf").string(); }
    void write_dspf(string_view text) const {
        std::ofstream(dspf_path(), std::ios::binary) << text;
    }

    Database load() const {
        LoadOptions options;
        options.path = (dir / "main.sp").string();
        Database db;
        LoadError error;
        CHECK(spice::query::load(options, db, error));
        return db;
    }
};

// A DSPF of one net `A` whose block is a chain of `n` parasitic
// resistors, each with a `+` line and a comment after it: `R0` from `A`
// to `A:1`, `R1` from `A:1` to `A:2`, ...
string chain_dspf(int n) {
    string dspf =
        "*|DSPF 1.5\n*|GROUND_NET VSS\n.SUBCKT big A VSS\n*|NET A 1e-15\n*|P (A I 0 0 0)\n";
    for (int k = 0; k < n; ++k) {
        const string from = k == 0 ? "A" : "A:" + std::to_string(k);
        dspf += "R" + std::to_string(k) + " " + from + " A:" + std::to_string(k + 1);
        dspf += "\n+ 1.5\n* a comment\n";
    }
    return dspf + ".ENDS\n";
}

const int kChain = 2000;

// ------------------------------------------------------------- the read

const char* const kTwoBlocks =
    "*|DSPF 1.0\n.SUBCKT t A B\n*|NET A 1e-15\n*|P (A I 0 0 0)\nR1 A A:1 10\n+ $ comment\n"
    "C1 A:1 0 1f\n*|NET B 2e-15\n*|P (B I 0 0 0)\nR2 B B:1 1\nR3 B:1 B:2 2\nRX B:2 A 5\n"
    "C2 B:2 0 1f\n* Instance Section\nM1 A B 0 0 n\n.ENDS\n";

// The text that the parser reads, the line of the file of each of its
// lines, and what is held of a block.
void test_text_for_the_parser() {
    const TempDeck deck("text", kTwoBlocks);
    spice::DecodedText text;
    dspf::IncludedRead read;
    string error;
    CHECK(dspf::read_included(deck.dspf_path(), text, read, error, std::size_t{1} << 20));
    // the records of the first block follow a line that the parser reads;
    // `RX` touches the net `A`: a device
    CHECK(text.text == "*|DSPF 1.0\n.SUBCKT t A B\n*|NET A 1e-15\n*|P (A I 0 0 0)\nRX B:2 A 5\n"
                       "* Instance Section\nM1 A B 0 0 n\n.ENDS\n");
    const std::uint32_t lines[] = {1, 2, 3, 4, 12, 14, 15, 16};
    for (std::uint32_t k = 0; k < 8; ++k) CHECK(read.lines.file_line(k + 1) == lines[k]);
    CHECK(read.stray.count == 1 && read.stray.first_line == 12);
    CHECK(read.blocks.size() == 2);
    const dspf::DspfNet& b = read.blocks[1].net;
    CHECK(b.r.count == 2 && b.r.sum == 3.0 && b.c.count == 1 && !b.unchecked);
}

// A block over the limit is counted with no connectivity check, and not
// held.
void test_a_block_too_large() {
    const TempDeck deck("large", kTwoBlocks);
    spice::DecodedText text;
    dspf::IncludedRead read;
    string error;
    CHECK(dspf::read_included(deck.dspf_path(), text, read, error, 8));
    const dspf::DspfNet& b = read.blocks[1].net;
    CHECK(b.r.count == 2 && b.c.count == 1 && b.unchecked);
    CHECK(text.text.find("R3 ") == string::npos);
    CHECK(text.text.find("RX B:2 A 5") != string::npos);
}

// ------------------------------------------------------ the reads again

// The physical view of a net lists the pins of its parasitic lines; the
// logical view has none of them.
void test_physical_view() {
    const TempDeck deck("physical", chain_dspf(kChain));
    const Database db = deck.load();
    Page page;
    page.limit = 1;
    NetInfo info;
    QueryError error;
    CHECK(net_info(db, "x1", "a", NetView::Physical, page, info, error));
    // each resistor has its two pins on the net
    CHECK(info.total == 2 * kChain);
    CHECK(info.connections.items.size() == 1 && info.connections.items[0].element == "R0");
    CHECK(info.connections.items[0].node == "A" && info.connections.has_next);
    CHECK(info.has_parasitics && info.parasitics.r_count == kChain);

    CHECK(net_info(db, "x1", "a", NetView::Logical, page, info, error));
    CHECK(info.total == 0 && info.caveats.size() == 1);
    // a node of the block is the net of the block
    CHECK(net_info(db, "x1", "a:7", NetView::Logical, page, info, error));
    CHECK(info.net == "A" && info.caveats.size() == 2);
    CHECK(!net_info(db, "x1", "a:999999", NetView::Logical, page, info, error));
    CHECK(error.kind == QueryError::Kind::NotFound);
}

// The parasitic pins on a set of nodes, what the parasitic lines say of
// a node, and a parasitic line by its element name.
void test_reads_by_node_and_name() {
    const TempDeck deck("by_node", chain_dspf(kChain));
    const Database db = deck.load();
    const DefId def = find_def(db, "big").def;
    QueryError error;

    NameSet nodes;
    for (int k = 1; k <= kChain; ++k) nodes.add("a:" + std::to_string(k));
    std::vector<dspf::ParasiticPin> pins;
    CHECK(dspf::parasitic_pins(db, def, nodes, pins, error));
    // every pin but the first one of `R0`, which is on `A`
    CHECK(pins.size() == 2 * kChain - 1);
    CHECK(pins[0].element == "R0" && pins[0].pin == 1 && pins[0].node == "A:1");
    CHECK(pins[0].line == 6 && pins[1].line == 9);

    const string last = "A:" + std::to_string(kChain);
    dspf::NodeFacts facts;
    CHECK(dspf::node_facts(db, def, "a:" + std::to_string(kChain), facts, error));
    CHECK(facts.has_block && facts.block == 0 && facts.touched && facts.spelled == last);
    CHECK(dspf::node_facts(db, def, "nowhere", facts, error));
    CHECK(!facts.has_block && !facts.touched && facts.spelled.empty());

    dspf::NamedLine named;
    CHECK(dspf::parasitic_named(db, def, "r" + std::to_string(kChain - 1), named, error));
    CHECK(named.dspf != nullptr && named.line == 6 + 3 * (kChain - 1));
    CHECK(named.statement.find(last) != string::npos);
    CHECK(named.statement.find("1.5") != string::npos);
    CHECK(dspf::parasitic_named(db, def, "r" + std::to_string(kChain), named, error));
    CHECK(named.dspf == nullptr && !named.close.empty());
}

// A parasitic line is an element of its definition: its path names it,
// and no path goes on below it.
void test_a_parasitic_element() {
    const TempDeck deck("element", chain_dspf(4));
    const Database db = deck.load();
    ElementInfo info;
    QueryError error;
    CHECK(element_info(db, "x1.r3", info, error));
    CHECK(info.kind == "resistor" && info.def == "big" && info.loc.line == 15);
    CHECK(info.pins.size() == 2 && info.pins[0].net == "A:3" && info.pins[1].net == "A:4");
    CHECK(info.params.size() == 1 && info.params[0].name == "r" && info.params[0].text == "1.5");
    // the same element again: it is kept, not read again
    CHECK(element_info(db, "X1.R3", info, error) && info.path == "x1.r3");

    CHECK(!element_info(db, "x1.r3.m1", info, error));
    CHECK(error.kind == QueryError::Kind::BadArgument);
    CHECK(error.message.find("is a resistor, not a subckt instance") != string::npos);
    CHECK(!element_info(db, "x1.r9", info, error));
    CHECK(error.kind == QueryError::Kind::NotFound && error.suggestions.size() == 4);
}

// The text of a definition from a DSPF is that of the file, with the
// parasitic lines that the parser did not read.
void test_text_of_a_definition() {
    const TempDeck deck("subckt_text", chain_dspf(4));
    const Database db = deck.load();
    Page page;
    page.limit = 3;
    page.has_cursor = true;
    page.cursor = "3";
    SubcktText text;
    QueryError error;
    CHECK(subckt_text(db, "big", page, text, error));
    // lines 3 to 18 of the file: the page starts at line 6
    CHECK(text.loc.line == 3 && text.first_line == 6);
    CHECK(text.lines.total == 16 && text.lines.items.size() == 3);
    CHECK(text.lines.items[0] == "R0 A A:1" && text.lines.items[1] == "+ 1.5");
    CHECK(text.lines.items[2] == "* a comment");
}

// A read after the file changed is an error that says so; a file that is
// gone changed.
void test_a_file_that_changed() {
    const TempDeck deck("changed", chain_dspf(4));
    const Database db = deck.load();
    NetInfo info;
    QueryError error;
    CHECK(net_info(db, "x1", "a", NetView::Physical, Page{}, info, error));

    deck.write_dspf(chain_dspf(5));
    CHECK(!net_info(db, "x1", "a", NetView::Physical, Page{}, info, error));
    CHECK(error.kind == QueryError::Kind::SourceChanged);
    CHECK(error.message.find("changed since the load") != string::npos);
    ElementInfo element;
    CHECK(!element_info(db, "x1.r3", element, error));
    CHECK(error.kind == QueryError::Kind::SourceChanged);

    fs::remove(deck.dspf_path());
    CHECK(!net_info(db, "x1", "a", NetView::Physical, Page{}, info, error));
    CHECK(error.kind == QueryError::Kind::SourceChanged);
}

} // namespace

int main() {
    test_text_for_the_parser();
    test_a_block_too_large();
    test_physical_view();
    test_reads_by_node_and_name();
    test_a_parasitic_element();
    test_text_of_a_definition();
    test_a_file_that_changed();
    return test_result("included tests");
}
