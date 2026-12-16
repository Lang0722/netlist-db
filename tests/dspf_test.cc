// The DSPF reader: the lines of a file in chunks, the blocks and their
// edges, which R and C lines of a block are parasitics, a block over the size
// that is held, and how the names of a back-annotated file fit the netlist.
#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "query/dspf/back_annotated/terminal.h"
#include "query/dspf/diags.h"
#include "query/dspf/fit.h"
#include "query/dspf/format/classify.h"
#include "query/dspf/format/edges.h"
#include "query/dspf/format/facts.h"
#include "query/dspf/format/lines.h"
#include "query/dspf/format/scanner.h"
#include "query/dspf/format/source.h"
#include "temp_folder.h"

using namespace spice::query::dspf;
using spice::query::Diag;
using spice::query::ElemKind;
using spice::query::NameSet;
using std::string;
using std::string_view;

namespace {

bool cut_at(string_view bytes, std::size_t wanted) {
    std::size_t cut = 0;
    return cut_point(bytes, cut) && cut == wanted;
}

bool no_cut(string_view bytes) {
    std::size_t cut = 0;
    return !cut_point(bytes, cut);
}

// What a scan saw of each block
struct SeenBlock {
    DspfNet net;
    std::size_t held = 0;    // the bytes that the block held when it ended
    std::size_t records = 0; // the records held (the own one of the net first)
    std::size_t inst_pins = 0;
};

struct Seen : Sink {
    std::vector<SeenBlock> blocks;
    string text; // the lines that the parser reads

    bool reads_text() const override { return true; }
    void block(const ReadBlock& block) override {
        blocks.push_back({held_net(block), block.buf.held_bytes(), block.buf.records.size(),
                          block.buf.inst_pins.size()});
    }
    void line(std::uint32_t, string_view full, bool parser_reads) override {
        if (parser_reads) text += full;
    }
};

// Scans the file `text` with the block limit `limit`.
Seen scan(const string& text, std::size_t limit) {
    const TempFolder folder;
    const string path = folder.write("t.dspf", text).string();
    Heads heads;
    string error;
    EXPECT_TRUE(read_facts(path, WantWords::No, heads, error));
    Lines lines;
    EXPECT_TRUE(lines.open(path, LineStart{}, Ahead::No, error));
    Seen seen;
    EXPECT_TRUE(Scanner(heads.facts, seen, limit).run(lines));
    return seen;
}

// The `*|I` record of the pin `A` of the instance `XI<k>`
string inst_record(std::size_t k) {
    const string x = "XI" + std::to_string(k);
    return "*|I (" + x + ":A " + x + " A I 0 0 0)\n";
}

constexpr std::size_t kLimit = 4096;
// The bytes of the longest line of these tests, with its names: a block
// holds at most the limit plus that.
constexpr std::size_t kLine = 200;

const char* const kTwoBlocks =
    "*|DSPF 1.0\n.SUBCKT t A B\n*|NET A 1e-15\n*|P (A I 0 0 0)\nR1 A A:1 10\n+ $ comment\n"
    "C1 A:1 0 1f\n*|NET B 2e-15\n*|P (B I 0 0 0)\nR2 B B:1 1\nR3 B:1 B:2 2\nRX B:2 A 5\n"
    "C2 B:2 0 1f\n* Instance Section\nM1 A B 0 0 n\n.ENDS\n";

// The terminal that `pin` names of an element with `pins` nodes; -1: none
int terminal(ElemKind kind, std::size_t pins, string_view pin, char letter = '?') {
    std::size_t found = 0;
    return terminal_of(kind, letter, pins, pin, found) ? static_cast<int>(found) : -1;
}

} // namespace

TEST(DspfLines, CutAfterWholeLines) {
    EXPECT_TRUE(cut_at("a\nb\nc", 4));
    // a line that ends with `\` joins the next one
    EXPECT_TRUE(cut_at("a\nb \\\r\nc", 2));
    EXPECT_TRUE(no_cut("a \\\nb"));
    // a lone CR ends a line; a CR at the end can be that of a CR LF
    EXPECT_TRUE(cut_at("a\rb\rc", 4));
    EXPECT_TRUE(cut_at("a\rb\r", 2));
    // the trimming of the join of the parser: the white space of Unicode
    // (a no-break space) and a byte order mark; a byte that is not UTF-8
    // is no white space
    EXPECT_TRUE(cut_at("a\nb \\\xc2\xa0\nc", 2));
    EXPECT_TRUE(cut_at("a\nb \\\xef\xbb\xbf\nc", 2));
    EXPECT_TRUE(cut_at("a\nb \\\xff\nc", 7));
    std::vector<std::uint32_t> starts;
    line_starts("a\r\nb\rc\nd", starts);
    EXPECT_EQ(starts, (std::vector<std::uint32_t>{0, 3, 5, 7}));
}

TEST(DspfLines, LinesNumbersAndOffsets) {
    const TempFolder folder;
    const string path = folder.write("t.dspf", "\xef\xbb\xbf* a\r\nb\rc \\\nd\n\xe9\n").string();
    struct Got {
        std::uint32_t number;
        string body;
        std::uint64_t offset;
    };
    const std::vector<Got> wanted = {
        {1, "* a", 0}, {2, "b", 8}, {3, "c  d", 10}, {4, "", 14}, {5, "\xef\x9f\xa9", 16}};
    for (Ahead ahead : {Ahead::Thread, Ahead::No}) {
        SCOPED_TRACE(ahead == Ahead::Thread ? "read ahead" : "no read ahead");
        Lines lines;
        string error;
        EXPECT_TRUE(lines.open(path, LineStart{}, ahead, error));
        std::size_t k = 0;
        Line line;
        while (lines.next(line)) {
            ASSERT_LT(k, wanted.size());
            EXPECT_EQ(line.number, wanted[k].number);
            EXPECT_EQ(line.body, wanted[k].body);
            EXPECT_EQ(line.start.offset, wanted[k].offset);
            ++k;
        }
        EXPECT_EQ(k, wanted.size());
        EXPECT_TRUE(lines.error().empty());
        EXPECT_EQ(lines.notes().first_non_utf8, 5u);
        EXPECT_EQ(lines.notes().first_lone_cr, 2u);
    }
    // from a line start
    Lines lines;
    string error;
    Line line;
    EXPECT_TRUE(lines.open(path, LineStart{8, 2}, Ahead::No, error));
    EXPECT_TRUE(lines.next(line));
    EXPECT_EQ(line.body, "b");
    EXPECT_EQ(line.number, 2u);
}

// A file with CR line ends only is cut into chunks like any other, and
// its lines are those of the parser.
TEST(DspfLines, LoneCrFileInChunks) {
    const string one = "* " + string(100, 'x') + "\r";
    const std::size_t count = ((std::size_t{4} << 20) / one.size()) * 3;
    string bytes;
    for (std::size_t k = 0; k < count; ++k) bytes += one;
    const TempFolder folder;
    const string path = folder.write("t.dspf", bytes).string();
    Lines lines;
    string error;
    EXPECT_TRUE(lines.open(path, LineStart{}, Ahead::Thread, error));
    std::size_t read = 0;
    LineStart last;
    Line line;
    while (lines.next(line)) {
        ++read;
        last = line.start;
    }
    EXPECT_EQ(read, count);
    EXPECT_EQ(last.offset, (count - 1) * one.size());
}

// A run of lines that `\` joins with no end in `kMaxChunk` bytes is an
// error, not one chunk without bound.
TEST(DspfLines, NoLineEndIsAnError) {
    const string one = "R1 a b " + string(1000, 'x') + " \\\n";
    string bytes;
    for (std::size_t k = 0; k < kMaxChunk / one.size() + 2; ++k) bytes += one;
    const TempFolder folder;
    const string path = folder.write("t.dspf", bytes).string();
    for (Ahead ahead : {Ahead::Thread, Ahead::No}) {
        SCOPED_TRACE(ahead == Ahead::Thread ? "read ahead" : "no read ahead");
        Lines lines;
        string error;
        EXPECT_TRUE(lines.open(path, LineStart{}, ahead, error));
        Line line;
        while (lines.next(line)) {
        }
        EXPECT_EQ(lines.error().find("no line ends in 64 MiB"), 0u);
    }
}

// A file that is not there cannot be opened.
TEST(DspfLines, MissingFile) {
    Lines lines;
    string error;
    EXPECT_FALSE(lines.open("/no/such/folder/t.dspf", LineStart{}, Ahead::No, error));
    EXPECT_EQ(error, "No such file or directory (os error 2)");
}

TEST(DspfSyntax, KindsAndRecords) {
    EXPECT_EQ(kind_of("   ").type, Kind::Type::Blank);
    EXPECT_EQ(kind_of(" *|NET a 1f").type, Kind::Type::Record);
    EXPECT_EQ(kind_of(" *|NET a 1f").text, "NET a 1f");
    EXPECT_TRUE(kind_of("* instance SECTION").section);
    EXPECT_FALSE(kind_of("* devices").section);
    EXPECT_EQ(kind_of("+ 1").type, Kind::Type::Plus);
    EXPECT_EQ(kind_of("$ x").type, Kind::Type::Dollar);
    EXPECT_EQ(kind_of(".SUBCKT t a").word, ".SUBCKT");
    EXPECT_TRUE(kind_of("R1 a b 1").is_rc());
    EXPECT_EQ(kind_of("c1 a b 1").rc_letter(), RcLetter::C);
    EXPECT_FALSE(kind_of("M1 a b c d n").is_rc());
    EXPECT_TRUE(kind_of("M1 a b c d n").is_statement());

    const Record net = record_of("NET out 1.5e-15");
    EXPECT_EQ(net.type, Record::Type::Net);
    EXPECT_EQ(net.name, "out");
    EXPECT_TRUE(net.has_total_cap);
    EXPECT_EQ(net.total_cap, 1.5e-15);
    EXPECT_FALSE(record_of("NET out c*2").has_total_cap);
    EXPECT_EQ(record_of("net").type, Record::Type::Other);
    EXPECT_EQ(record_of("DIVIDER |").character, "|");
    EXPECT_EQ(record_of("DELIMITER").character, ":");
    EXPECT_EQ(record_of("DSPF 1.5").type, Record::Type::Other);

    const Record pin = record_of("I (M1:D M1 D B 0 0 0)");
    string_view node;
    string_view instance;
    string_view name;
    EXPECT_EQ(pin.type, Record::Type::Node);
    EXPECT_EQ(pin.node, NodeRecord::I);
    EXPECT_TRUE(record_node(pin.rest, node));
    EXPECT_EQ(node, "M1:D");
    EXPECT_TRUE(inst_pin(pin.rest, ":", instance, name));
    EXPECT_EQ(instance, "M1");
    EXPECT_EQ(name, "D");
    // a record with fewer fields splits its first at the last delimiter
    EXPECT_TRUE(inst_pin("(XA/M1:D)", ":", instance, name));
    EXPECT_EQ(instance, "XA/M1");
    EXPECT_EQ(name, "D");
    EXPECT_FALSE(inst_pin("(M1)", ":", instance, name));
}

TEST(DspfSyntax, RcValues) {
    auto value = [](string_view line, RcLetter letter, double& out) {
        RcWords words;
        return read_rc_words(line, words) && rc_value(words, letter, out);
    };
    double v = 0;
    EXPECT_TRUE(value("R1 a b 10", RcLetter::R, v));
    EXPECT_EQ(v, 10);
    EXPECT_TRUE(value("R1 a b tc1=1 R=2k", RcLetter::R, v));
    EXPECT_EQ(v, 2000);
    EXPECT_TRUE(value("C1 a b '1f' $ note 5", RcLetter::C, v));
    EXPECT_EQ(v, 1e-15);
    // an expression, a parameter name, a value on the next line
    EXPECT_FALSE(value("R1 a b 'k*2'", RcLetter::R, v));
    EXPECT_FALSE(value("R1 a b rval", RcLetter::R, v));
    EXPECT_FALSE(value("R1 a b", RcLetter::R, v));
    RcWords words;
    EXPECT_FALSE(read_rc_words("R1 a $ b 1", words));
    EXPECT_EQ(rc_words("R1 a b 1 $ c").size(), 4u);
}

TEST(DspfEdges, Blocks) {
    const std::vector<string> lines = {
        ".SUBCKT t A",    "*|NET A 1e-15", "*|P (A I 0 0 0)",    "R1 A A:1 10", "+ $ more",
        ".param x=1",     "C1 A:1 0 1f",   "*|NET B",            "* Instance Section",
        "R9 A B 1",       "*|NET C",       "M1 a b c d n",       ".ENDS",
    };
    const std::vector<Edge> wanted = {
        Edge::Outside, Edge::Start, Edge::Inside, Edge::Inside,  Edge::Inside,
        Edge::Inside,  Edge::Inside, Edge::Start,  Edge::End,     Edge::Outside,
        Edge::Start,   Edge::End,    Edge::Outside,
    };
    BlockEdges edges;
    for (std::size_t k = 0; k < lines.size(); ++k) {
        Record record;
        const Edge edge = edges.line(static_cast<std::uint32_t>(k + 1), kind_of(lines[k]), record);
        EXPECT_EQ(edge, wanted[k]);
        if (k == 1) {
            EXPECT_EQ(record.name, "A");
            EXPECT_EQ(edges.def_line(), 1u);
        }
    }
    EXPECT_EQ(edges.def_line(), kTopLevelLines);
}

// Resistors in any order; a resistor to another net (`vdd`, a port); a
// capacitor that touches no node of the block.
TEST(DspfClassify, PicksParasiticsInAnyOrder) {
    NameSet nets;
    for (const char* name : {"out", "vdd", "vss", "0"}) nets.add(name);
    BlockBuf block;
    block.begin(0, "OUT", false, 0, LineStart{});
    block.add_record(NodeRecord::I, "m1:d");
    const std::vector<string> lines = {
        "R1 out:2 OUT:3 1", "R2 out:1 out:2 1", "R3 out out:1 1",  "R4 out:3 M1:D 1",
        "C1 out:2 vss 1f",  "C2 out:7 vss 1f",  "R5 out:3 vdd 1",  "C3 m9:a m9:b 1f",
        "C4 vss out:1 1f",
    };
    for (const string& text : lines) {
        RcWords words;
        EXPECT_TRUE(read_rc_words(text, words));
        RcLine line;
        line.letter = kind_of(text).rc_letter();
        block.add_rc(line, words);
    }
    std::vector<Pin> pins;
    BlockNodes nodes;
    classify(block, nets, ":", pins, nodes);
    const std::vector<Pin> wanted = {Pin::Both, Pin::Both,  Pin::Both, Pin::Both,  Pin::First,
                                     Pin::First, Pin::None, Pin::None, Pin::Second};
    EXPECT_EQ(pins, wanted);
    auto holds = [&](string_view name) {
        spice::query::Sym node;
        return block.find_node(name, node) && nodes.holds(node);
    };
    EXPECT_TRUE(holds("out:3"));
    EXPECT_TRUE(holds("M1:d"));
    EXPECT_FALSE(holds("vdd"));
    EXPECT_FALSE(holds("nowhere"));
}

// The text that the parser reads, and the sums of a block.
TEST(DspfScanner, KeptText) {
    const Seen seen = scan(kTwoBlocks, std::size_t{1} << 20);
    // the records of the first block follow a line that the parser reads;
    // `RX` touches the net `A`: a device
    EXPECT_EQ(seen.text,
              "*|DSPF 1.0\n.SUBCKT t A B\n*|NET A 1e-15\n*|P (A I 0 0 0)\nRX B:2 A 5\n"
              "* Instance Section\nM1 A B 0 0 n\n.ENDS\n");
    ASSERT_EQ(seen.blocks.size(), 2u);
    const DspfNet& b = seen.blocks[1].net;
    EXPECT_EQ(b.name, "B");
    EXPECT_TRUE(b.has_total_cap);
    EXPECT_EQ(b.total_cap, 2e-15);
    EXPECT_EQ(b.pins, 1u);
    EXPECT_EQ(b.r.count, 2u);
    EXPECT_EQ(b.r.sum, 3.0);
    EXPECT_EQ(b.c.count, 1u);
    EXPECT_FALSE(b.unchecked);
    EXPECT_EQ(b.index, 1u);
    EXPECT_EQ(b.at.line, 8u);
}

// A block over the limit is counted with no connectivity check, and not
// held.
TEST(DspfScanner, BlockTooLarge) {
    const Seen seen = scan(kTwoBlocks, 8);
    ASSERT_EQ(seen.blocks.size(), 2u);
    const DspfNet& b = seen.blocks[1].net;
    EXPECT_EQ(b.r.count, 2u);
    EXPECT_EQ(b.c.count, 1u);
    EXPECT_TRUE(b.unchecked);
    EXPECT_EQ(seen.text.find("R3 "), string::npos);
    EXPECT_NE(seen.text.find("RX B:2 A 5"), string::npos);
}

// A block made only of records: once it is over the limit, the next
// records are counted, not held.
TEST(DspfScanner, RecordsPastTheLimitAreCounted) {
    const std::size_t n = 5000;
    string text = "*|DSPF 1.5\n.SUBCKT t A\n*|NET A 1e-15\n";
    for (std::size_t k = 0; k < n; ++k) text += inst_record(k);
    text += ".ENDS\n";
    const Seen seen = scan(text, kLimit);
    ASSERT_FALSE(seen.blocks.empty());
    const SeenBlock& b = seen.blocks[0];
    EXPECT_TRUE(b.net.unchecked);
    EXPECT_LE(b.held, kLimit + kLine);
    // every record is counted: held, or past the limit
    EXPECT_EQ(b.net.pins, n);
    EXPECT_EQ(b.records - 1 + b.net.records_past_limit, n);
    EXPECT_EQ(b.inst_pins + b.net.records_past_limit, n);
    EXPECT_GT(b.net.records_past_limit, n - 100);
}

// Records after the block went over the limit by its R lines are counted,
// not held; the records before it stay.
TEST(DspfScanner, RecordsAfterAnOverflowAreCounted) {
    string text = "*|DSPF 1.5\n.SUBCKT t A\n*|NET A 1e-15\n*|P (A I 0 0 0)\n" + inst_record(0);
    const std::size_t r = 2000;
    for (std::size_t k = 0; k < r; ++k) {
        text += "R" + std::to_string(k) + " A:" + std::to_string(k) + " A:" +
                std::to_string(k + 1) + " 1\n";
    }
    const std::size_t s = 3000;
    for (std::size_t k = 0; k < s; ++k) text += "*|S (A:" + std::to_string(k) + " 0 0)\n";
    text += inst_record(1);
    text += ".ENDS\n*|NET B\n*|P (B I 0 0 0)\nR9 B B:1 1\n";
    const Seen seen = scan(text, kLimit);
    ASSERT_EQ(seen.blocks.size(), 2u);
    const SeenBlock& a = seen.blocks[0];
    EXPECT_TRUE(a.net.unchecked);
    EXPECT_LE(a.held, kLimit + kLine);
    // the own record, `*|P` and the first `*|I` came before the overflow
    EXPECT_EQ(a.records, 3u);
    EXPECT_EQ(a.inst_pins, 1u);
    EXPECT_EQ(a.net.records_past_limit, s + 1);
    EXPECT_EQ(a.net.pins, 3u);
    EXPECT_EQ(a.net.r.count, r);
    // the next block starts afresh
    const SeenBlock& b = seen.blocks[1];
    EXPECT_FALSE(b.net.unchecked);
    EXPECT_EQ(b.records, 2u);
    EXPECT_EQ(b.net.records_past_limit, 0u);
    EXPECT_EQ(b.net.r.count, 1u);
}

// A scan stops after the block that it was asked to stop at.
TEST(DspfScanner, ScanOfOneBlock) {
    const TempFolder folder;
    const string path = folder.write("t.dspf", kTwoBlocks).string();
    Heads heads;
    string error;
    EXPECT_TRUE(read_facts(path, WantWords::Yes, heads, error));
    EXPECT_EQ(heads.names, (std::vector<string>{"A", "B"}));
    EXPECT_EQ(heads.facts.subckt, "t");
    EXPECT_TRUE(heads.facts.nets.has("a"));
    EXPECT_TRUE(heads.facts.nets.has("GND"));
    EXPECT_FALSE(heads.facts.nets.has("a:1"));
    EXPECT_TRUE(heads.words.may_hold("m1"));
    EXPECT_TRUE(heads.words.may_hold("N"));
    EXPECT_FALSE(heads.words.may_hold("r2"));
    // the second block starts at its line 8
    Lines lines;
    const string before = string(kTwoBlocks).substr(0, string(kTwoBlocks).find("*|NET B"));
    EXPECT_TRUE(lines.open(path, LineStart{before.size(), 8}, Ahead::No, error));
    Seen seen;
    EXPECT_TRUE(Scanner(heads.facts, seen).run(lines, 1, 1));
    ASSERT_EQ(seen.blocks.size(), 1u);
    EXPECT_EQ(seen.blocks[0].net.index, 1u);
    EXPECT_EQ(seen.blocks[0].net.at.offset, before.size());
}

// A stamp sees a file of another size, and a file that is gone.
TEST(DspfFile, StampSeesAnotherSize) {
    const TempFolder folder;
    const string path = folder.write("t.dspf", "*|DSPF\n").string();
    Stamp stamp;
    string error;
    ReadError changed;
    EXPECT_TRUE(Stamp::of(path, stamp, error));
    EXPECT_TRUE(stamp.check(path, changed));
    folder.write("t.dspf", "*|DSPF\n* more\n");
    EXPECT_FALSE(stamp.check(path, changed));
    EXPECT_TRUE(changed.changed);
    std::filesystem::remove(path);
    EXPECT_FALSE(stamp.check(path, changed));
    EXPECT_TRUE(changed.changed);
    EXPECT_FALSE(Stamp::of(path, stamp, error));
    EXPECT_EQ(error, "No such file or directory (os error 2)");
}

TEST(DspfFile, IsDspfFile) {
    const TempFolder folder;
    EXPECT_TRUE(is_dspf_file(folder.write("t.dspf", "* a netlist\n\n  *|dspf 1.0\n").string()));
    string late = "* a netlist\n";
    for (int k = 0; k < 50; ++k) late += "* line\n";
    EXPECT_FALSE(is_dspf_file(folder.write("t.sp", late + "*|DSPF 1.0\n").string()));
    EXPECT_FALSE(is_dspf_file("/no/such/folder/t.dspf"));
}

TEST(DspfNames, DefaultTerminals) {
    EXPECT_EQ(terminal(ElemKind::Mosfet, 4, "G"), 1);
    EXPECT_EQ(terminal(ElemKind::Mosfet, 4, "drain"), 0);
    EXPECT_EQ(terminal(ElemKind::Mosfet, 4, "b"), 3);
    EXPECT_EQ(terminal(ElemKind::Mosfet, 4, "Q"), -1);
    EXPECT_EQ(terminal(ElemKind::Bjt, 3, "E"), 2);
    EXPECT_EQ(terminal(ElemKind::Bjt, 3, "S"), -1);
    EXPECT_EQ(terminal(ElemKind::Resistor, 2, "PLUS"), 0);
    EXPECT_EQ(terminal(ElemKind::Resistor, 2, "N"), 1);
    EXPECT_EQ(terminal(ElemKind::Diode, 2, "C"), 1);
    EXPECT_EQ(terminal(ElemKind::Capacitor, 2, "2"), 1);
    EXPECT_EQ(terminal(ElemKind::Capacitor, 2, "3"), -1);
    EXPECT_EQ(terminal(ElemKind::Capacitor, 2, "0"), -1);
    EXPECT_EQ(terminal(ElemKind::Inductor, 2, "A"), -1);
    EXPECT_EQ(terminal(ElemKind::Other, 3, "g", 'j'), 1);
    EXPECT_EQ(terminal(ElemKind::Other, 3, "g", 'e'), -1);
    EXPECT_EQ(terminal_names(ElemKind::Mosfet, 'm'), "D, G, S, B");
    EXPECT_EQ(terminal_names(ElemKind::Resistor, 'r'), "A or P, M or B or C or N, S");
    EXPECT_EQ(terminal_names(ElemKind::Inductor, 'l'), "no default names (only terminal numbers)");
}

TEST(DspfNames, MissesCapExamples) {
    Misses misses;
    for (int k = 0; k < 9; ++k) {
        misses.add(k % 2 == 0 ? NameOf::Record : NameOf::Block, [&] { return std::to_string(k); });
    }
    EXPECT_EQ(misses.records, 5u);
    EXPECT_EQ(misses.blocks, 4u);
    ASSERT_EQ(misses.examples.size(), kExamples);
    EXPECT_EQ(misses.examples[4], "4");
}

TEST(DspfNames, OneDiagnosticPerReason) {
    NameFit fit;
    Misses& instances = fit.of(Reason::InstanceMissing);
    instances.add(NameOf::Block, [] { return string("`XB9/mid` (no `XB9` in `top`)"); });
    instances.add(NameOf::Record, [] {
        return string("`XB9/M1` of `*|NET a` (no `XB9` in `top`)");
    });
    fit.of(Reason::PinUnknown).add(NameOf::Record, [] {
        return string("`XB0/XI0/MN1:Q` (a mosfet)");
    });
    std::vector<Diag> diags;
    fit_diags(fit, FitPlace{"top.dspf", {0, 2}, "top"}, diags);
    ASSERT_EQ(diags.size(), 2u);
    EXPECT_EQ(string(diags[0].code), "dspf_path_instance_missing");
    EXPECT_EQ(string(diags[1].code), "dspf_pin_unknown");
    EXPECT_TRUE(diags[0].has_loc);
    EXPECT_EQ(diags[0].loc.line, 2u);
    EXPECT_EQ(diags[0].message,
              "1 `*|NET` block and 1 `*|I` record of `top.dspf` name a path through an instance "
              "that `top` does not have below it: `XB9/mid` (no `XB9` in `top`), `XB9/M1` of "
              "`*|NET a` (no `XB9` in `top`): the blocks give no parasitics, and HSPICE does not "
              "expand the `*|NET` block that holds such a record (HSPICE: \"netlist missing "
              "instance\"): its net gets none of the R and C of the block, only the total "
              "capacitance of its `*|NET` line as one capacitor");
    EXPECT_EQ(diags[1].message,
              "1 `*|I` record of `top.dspf` names a pin that is no terminal of the element "
              "(HSPICE's default terminal names of `.option BA_TERMINAL`, or a port of an `X` "
              "line): `XB0/XI0/MN1:Q` (a mosfet): the pins are not matched. HSPICE expands the net "
              "all the same, with no message");
}
