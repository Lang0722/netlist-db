// Tests of the DSPF reader: the lines of a file in chunks, the blocks and
// their edges, which R and C lines of a block are parasitics, and a block
// over the size that is held; and of how the names of a back-annotated
// file fit the netlist: the default terminal names, the count of the
// names of a reason, and the diagnostic of each reason.
//
// The answers on the decks of the repository with a DSPF are compared
// with those of the Rust engine (see answers.py).
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include "check.h"
#include "query/dspf/back_annotated/terminal.h"
#include "query/dspf/diags.h"
#include "query/dspf/fit.h"
#include "query/dspf/format/classify.h"
#include "query/dspf/format/edges.h"
#include "query/dspf/format/facts.h"
#include "query/dspf/format/lines.h"
#include "query/dspf/format/scanner.h"
#include "query/dspf/format/source.h"

namespace {

namespace fs = std::filesystem;
using namespace spice::query::dspf;
using spice::query::Diag;
using spice::query::ElemKind;
using spice::query::NameSet;
using std::string;
using std::string_view;

// A file of the test `name` with the bytes `bytes`, in a temporary folder
// that is removed with it
struct TempFile {
    fs::path dir;
    string path;

    TempFile(const string& name, string_view bytes)
        : dir(fs::temp_directory_path() / ("spice_dspf_tests_" + name)) {
        fs::remove_all(dir);
        fs::create_directories(dir);
        path = (dir / "t.dspf").string();
        write(bytes);
    }
    ~TempFile() { fs::remove_all(dir); }

    void write(string_view bytes) const { std::ofstream(path, std::ios::binary) << bytes; }
};

// ------------------------------------------------------------------ lines

bool cut_at(string_view bytes, std::size_t wanted) {
    std::size_t cut = 0;
    return cut_point(bytes, cut) && cut == wanted;
}

bool no_cut(string_view bytes) {
    std::size_t cut = 0;
    return !cut_point(bytes, cut);
}

void test_cut_after_whole_lines() {
    CHECK(cut_at("a\nb\nc", 4));
    // a line that ends with `\` joins the next one
    CHECK(cut_at("a\nb \\\r\nc", 2));
    CHECK(no_cut("a \\\nb"));
    // a lone CR ends a line; a CR at the end can be that of a CR LF
    CHECK(cut_at("a\rb\rc", 4));
    CHECK(cut_at("a\rb\r", 2));
    // the trimming of the join of the parser: the white space of Unicode
    // (a no-break space) and a byte order mark; a byte that is not UTF-8
    // is no white space
    CHECK(cut_at("a\nb \\\xc2\xa0\nc", 2));
    CHECK(cut_at("a\nb \\\xef\xbb\xbf\nc", 2));
    CHECK(cut_at("a\nb \\\xff\nc", 7));
    std::vector<std::uint32_t> starts;
    line_starts("a\r\nb\rc\nd", starts);
    CHECK((starts == std::vector<std::uint32_t>{0, 3, 5, 7}));
}

void test_lines_numbers_and_offsets() {
    const TempFile file("lines", "\xef\xbb\xbf* a\r\nb\rc \\\nd\n\xe9\n");
    struct Got {
        std::uint32_t number;
        string body;
        std::uint64_t offset;
    };
    const std::vector<Got> wanted = {
        {1, "* a", 0}, {2, "b", 8}, {3, "c  d", 10}, {4, "", 14}, {5, "\xef\x9f\xa9", 16}};
    for (Ahead ahead : {Ahead::Thread, Ahead::No}) {
        Lines lines;
        string error;
        CHECK(lines.open(file.path, LineStart{}, ahead, error));
        std::size_t k = 0;
        Line line;
        while (lines.next(line)) {
            CHECK(k < wanted.size() && line.number == wanted[k].number &&
                  line.body == wanted[k].body && line.start.offset == wanted[k].offset);
            ++k;
        }
        CHECK(k == wanted.size() && lines.error().empty());
        CHECK(lines.notes().first_non_utf8 == 5 && lines.notes().first_lone_cr == 2);
    }
    // from a line start
    Lines lines;
    string error;
    Line line;
    CHECK(lines.open(file.path, LineStart{8, 2}, Ahead::No, error));
    CHECK(lines.next(line) && line.body == "b" && line.number == 2);
}

// A file with CR line ends only is cut into chunks like any other, and
// its lines are those of the parser.
void test_lone_cr_file_in_chunks() {
    const string one = "* " + string(100, 'x') + "\r";
    const std::size_t count = ((std::size_t{4} << 20) / one.size()) * 3;
    string bytes;
    for (std::size_t k = 0; k < count; ++k) bytes += one;
    const TempFile file("cr", bytes);
    Lines lines;
    string error;
    CHECK(lines.open(file.path, LineStart{}, Ahead::Thread, error));
    std::size_t read = 0;
    LineStart last;
    Line line;
    while (lines.next(line)) {
        ++read;
        last = line.start;
    }
    CHECK(read == count);
    CHECK(last.offset == (count - 1) * one.size());
}

// A run of lines that `\` joins with no end in `kMaxChunk` bytes is an
// error, not one chunk without bound.
void test_no_line_end_is_an_error() {
    const string one = "R1 a b " + string(1000, 'x') + " \\\n";
    string bytes;
    for (std::size_t k = 0; k < kMaxChunk / one.size() + 2; ++k) bytes += one;
    const TempFile file("join", bytes);
    for (Ahead ahead : {Ahead::Thread, Ahead::No}) {
        Lines lines;
        string error;
        CHECK(lines.open(file.path, LineStart{}, ahead, error));
        Line line;
        while (lines.next(line)) {
        }
        CHECK(lines.error().find("no line ends in 64 MiB") == 0);
    }
}

// A file that is not there cannot be opened.
void test_a_missing_file() {
    Lines lines;
    string error;
    CHECK(!lines.open("/no/such/folder/t.dspf", LineStart{}, Ahead::No, error));
    CHECK(error == "No such file or directory (os error 2)");
}

// ----------------------------------------------------------------- syntax

void test_kinds_and_records() {
    CHECK(kind_of("   ").type == Kind::Type::Blank);
    CHECK(kind_of(" *|NET a 1f").type == Kind::Type::Record);
    CHECK(kind_of(" *|NET a 1f").text == "NET a 1f");
    CHECK(kind_of("* instance SECTION").section && !kind_of("* devices").section);
    CHECK(kind_of("+ 1").type == Kind::Type::Plus && kind_of("$ x").type == Kind::Type::Dollar);
    CHECK(kind_of(".SUBCKT t a").word == ".SUBCKT");
    CHECK(kind_of("R1 a b 1").is_rc() && kind_of("c1 a b 1").rc_letter() == RcLetter::C);
    CHECK(!kind_of("M1 a b c d n").is_rc() && kind_of("M1 a b c d n").is_statement());

    const Record net = record_of("NET out 1.5e-15");
    CHECK(net.type == Record::Type::Net && net.name == "out");
    CHECK(net.has_total_cap && net.total_cap == 1.5e-15);
    CHECK(!record_of("NET out c*2").has_total_cap);
    CHECK(record_of("net").type == Record::Type::Other);
    CHECK(record_of("DIVIDER |").character == "|");
    CHECK(record_of("DELIMITER").character == ":");
    CHECK(record_of("DSPF 1.5").type == Record::Type::Other);

    const Record pin = record_of("I (M1:D M1 D B 0 0 0)");
    string_view node;
    string_view instance;
    string_view name;
    CHECK(pin.type == Record::Type::Node && pin.node == NodeRecord::I);
    CHECK(record_node(pin.rest, node) && node == "M1:D");
    CHECK(inst_pin(pin.rest, ":", instance, name) && instance == "M1" && name == "D");
    // a record with fewer fields splits its first at the last delimiter
    CHECK(inst_pin("(XA/M1:D)", ":", instance, name) && instance == "XA/M1" && name == "D");
    CHECK(!inst_pin("(M1)", ":", instance, name));
}

void test_rc_values() {
    auto value = [](string_view line, RcLetter letter, double& out) {
        RcWords words;
        return read_rc_words(line, words) && rc_value(words, letter, out);
    };
    double v = 0;
    CHECK(value("R1 a b 10", RcLetter::R, v) && v == 10);
    CHECK(value("R1 a b tc1=1 R=2k", RcLetter::R, v) && v == 2000);
    CHECK(value("C1 a b '1f' $ note 5", RcLetter::C, v) && v == 1e-15);
    // an expression, a parameter name, a value on the next line
    CHECK(!value("R1 a b 'k*2'", RcLetter::R, v));
    CHECK(!value("R1 a b rval", RcLetter::R, v));
    CHECK(!value("R1 a b", RcLetter::R, v));
    RcWords words;
    CHECK(!read_rc_words("R1 a $ b 1", words));
    CHECK(rc_words("R1 a b 1 $ c").size() == 4);
}

// ------------------------------------------------------------------ edges

void test_edges_of_blocks() {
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
        CHECK(edge == wanted[k]);
        if (k == 1) CHECK(record.name == "A" && edges.def_line() == 1);
    }
    CHECK(edges.def_line() == kTopLevelLines);
}

// --------------------------------------------------------------- classify

// Resistors in any order; a resistor to another net (`vdd`, a port); a
// capacitor that touches no node of the block.
void test_picks_parasitics_in_any_order() {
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
        CHECK(read_rc_words(text, words));
        RcLine line;
        line.letter = kind_of(text).rc_letter();
        block.add_rc(line, words);
    }
    std::vector<Pin> pins;
    BlockNodes nodes;
    classify(block, nets, ":", pins, nodes);
    const std::vector<Pin> wanted = {Pin::Both, Pin::Both,  Pin::Both, Pin::Both,  Pin::First,
                                     Pin::First, Pin::None, Pin::None, Pin::Second};
    CHECK(pins == wanted);
    auto holds = [&](string_view name) {
        spice::query::Sym node;
        return block.find_node(name, node) && nodes.holds(node);
    };
    CHECK(holds("out:3") && holds("M1:d") && !holds("vdd") && !holds("nowhere"));
}

// ---------------------------------------------------------------- scanner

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

// Scans `text` (the file of the test `name`) with the block limit `limit`.
Seen scan(const string& name, const string& text, std::size_t limit) {
    const TempFile file(name, text);
    Heads heads;
    string error;
    CHECK(read_facts(file.path, WantWords::No, heads, error));
    Lines lines;
    CHECK(lines.open(file.path, LineStart{}, Ahead::No, error));
    Seen seen;
    CHECK(Scanner(heads.facts, seen, limit).run(lines));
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

// The text that the parser reads, and the sums of a block.
void test_kept_text() {
    const Seen seen = scan("kept", kTwoBlocks, std::size_t{1} << 20);
    // the records of the first block follow a line that the parser reads;
    // `RX` touches the net `A`: a device
    CHECK(seen.text == "*|DSPF 1.0\n.SUBCKT t A B\n*|NET A 1e-15\n*|P (A I 0 0 0)\nRX B:2 A 5\n"
                       "* Instance Section\nM1 A B 0 0 n\n.ENDS\n");
    CHECK(seen.blocks.size() == 2);
    const DspfNet& b = seen.blocks[1].net;
    CHECK(b.name == "B" && b.has_total_cap && b.total_cap == 2e-15 && b.pins == 1);
    CHECK(b.r.count == 2 && b.r.sum == 3.0 && b.c.count == 1 && !b.unchecked);
    CHECK(b.index == 1 && b.at.line == 8);
}

// A block over the limit is counted with no connectivity check, and not
// held.
void test_a_block_too_large() {
    const Seen seen = scan("large", kTwoBlocks, 8);
    const DspfNet& b = seen.blocks[1].net;
    CHECK(b.r.count == 2 && b.c.count == 1 && b.unchecked);
    CHECK(seen.text.find("R3 ") == string::npos);
    CHECK(seen.text.find("RX B:2 A 5") != string::npos);
}

// A block made only of records: once it is over the limit, the next
// records are counted, not held.
void test_records_past_the_limit_are_counted() {
    const std::size_t n = 5000;
    string text = "*|DSPF 1.5\n.SUBCKT t A\n*|NET A 1e-15\n";
    for (std::size_t k = 0; k < n; ++k) text += inst_record(k);
    text += ".ENDS\n";
    const Seen seen = scan("records", text, kLimit);
    const SeenBlock& b = seen.blocks[0];
    CHECK(b.net.unchecked);
    CHECK(b.held <= kLimit + kLine);
    // every record is counted: held, or past the limit
    CHECK(b.net.pins == n);
    CHECK(b.records - 1 + b.net.records_past_limit == n);
    CHECK(b.inst_pins + b.net.records_past_limit == n);
    CHECK(b.net.records_past_limit > n - 100);
}

// Records after the block went over the limit by its R lines are counted,
// not held; the records before it stay.
void test_records_after_an_overflow_are_counted() {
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
    const Seen seen = scan("after", text, kLimit);
    const SeenBlock& a = seen.blocks[0];
    CHECK(a.net.unchecked);
    CHECK(a.held <= kLimit + kLine);
    // the own record, `*|P` and the first `*|I` came before the overflow
    CHECK(a.records == 3 && a.inst_pins == 1);
    CHECK(a.net.records_past_limit == s + 1);
    CHECK(a.net.pins == 3 && a.net.r.count == r);
    // the next block starts afresh
    const SeenBlock& b = seen.blocks[1];
    CHECK(!b.net.unchecked);
    CHECK(b.records == 2 && b.net.records_past_limit == 0 && b.net.r.count == 1);
}

// A scan stops after the block that it was asked to stop at.
void test_a_scan_of_one_block() {
    const TempFile file("one", kTwoBlocks);
    Heads heads;
    string error;
    CHECK(read_facts(file.path, WantWords::Yes, heads, error));
    CHECK((heads.names == std::vector<string>{"A", "B"}) && heads.facts.subckt == "t");
    CHECK(heads.facts.nets.has("a") && heads.facts.nets.has("GND") && !heads.facts.nets.has("a:1"));
    CHECK(heads.words.may_hold("m1") && heads.words.may_hold("N") && !heads.words.may_hold("r2"));
    // the second block starts at its line 8
    Lines lines;
    const string before = string(kTwoBlocks).substr(0, string(kTwoBlocks).find("*|NET B"));
    CHECK(lines.open(file.path, LineStart{before.size(), 8}, Ahead::No, error));
    Seen seen;
    CHECK(Scanner(heads.facts, seen).run(lines, 1, 1));
    CHECK(seen.blocks.size() == 1 && seen.blocks[0].net.index == 1);
    CHECK(seen.blocks[0].net.at.offset == before.size());
}

// ------------------------------------------------------------------ stamp

// A stamp sees a file of another size, and a file that is gone.
void test_stamp_sees_another_size() {
    const TempFile file("stamp", "*|DSPF\n");
    Stamp stamp;
    string error;
    ReadError changed;
    CHECK(Stamp::of(file.path, stamp, error));
    CHECK(stamp.check(file.path, changed));
    file.write("*|DSPF\n* more\n");
    CHECK(!stamp.check(file.path, changed) && changed.changed);
    fs::remove(file.path);
    CHECK(!stamp.check(file.path, changed) && changed.changed);
    CHECK(!Stamp::of(file.path, stamp, error));
    CHECK(error == "No such file or directory (os error 2)");
}

void test_is_dspf_file() {
    const TempFile dspf("is_dspf", "* a netlist\n\n  *|dspf 1.0\n");
    CHECK(is_dspf_file(dspf.path));
    string late = "* a netlist\n";
    for (int k = 0; k < 50; ++k) late += "* line\n";
    const TempFile netlist("is_netlist", late + "*|DSPF 1.0\n");
    CHECK(!is_dspf_file(netlist.path));
    CHECK(!is_dspf_file("/no/such/folder/t.dspf"));
}

// -------------------------------------------- the names of a file

// The terminal that `pin` names of an element with `pins` nodes; -1: none
int terminal(ElemKind kind, std::size_t pins, string_view pin, char letter = '?') {
    std::size_t found = 0;
    return terminal_of(kind, letter, pins, pin, found) ? static_cast<int>(found) : -1;
}

void test_default_terminals() {
    CHECK(terminal(ElemKind::Mosfet, 4, "G") == 1);
    CHECK(terminal(ElemKind::Mosfet, 4, "drain") == 0);
    CHECK(terminal(ElemKind::Mosfet, 4, "b") == 3);
    CHECK(terminal(ElemKind::Mosfet, 4, "Q") == -1);
    CHECK(terminal(ElemKind::Bjt, 3, "E") == 2);
    CHECK(terminal(ElemKind::Bjt, 3, "S") == -1);
    CHECK(terminal(ElemKind::Resistor, 2, "PLUS") == 0);
    CHECK(terminal(ElemKind::Resistor, 2, "N") == 1);
    CHECK(terminal(ElemKind::Diode, 2, "C") == 1);
    CHECK(terminal(ElemKind::Capacitor, 2, "2") == 1);
    CHECK(terminal(ElemKind::Capacitor, 2, "3") == -1);
    CHECK(terminal(ElemKind::Capacitor, 2, "0") == -1);
    CHECK(terminal(ElemKind::Inductor, 2, "A") == -1);
    CHECK(terminal(ElemKind::Other, 3, "g", 'j') == 1);
    CHECK(terminal(ElemKind::Other, 3, "g", 'e') == -1);
    CHECK(terminal_names(ElemKind::Mosfet, 'm') == "D, G, S, B");
    CHECK(terminal_names(ElemKind::Resistor, 'r') == "A or P, M or B or C or N, S");
    CHECK(terminal_names(ElemKind::Inductor, 'l') == "no default names (only terminal numbers)");
}

void test_misses_cap_examples() {
    Misses misses;
    for (int k = 0; k < 9; ++k) {
        misses.add(k % 2 == 0 ? NameOf::Record : NameOf::Block, [&] { return std::to_string(k); });
    }
    CHECK(misses.records == 5 && misses.blocks == 4 && misses.examples.size() == kExamples);
    CHECK(misses.examples[4] == "4");
}

void test_one_diagnostic_per_reason() {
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
    CHECK(diags.size() == 2);
    CHECK(string(diags[0].code) == "dspf_path_instance_missing");
    CHECK(string(diags[1].code) == "dspf_pin_unknown");
    CHECK(diags[0].has_loc && diags[0].loc.line == 2);
    CHECK(diags[0].message ==
          "1 `*|NET` block and 1 `*|I` record of `top.dspf` name a path through an instance "
          "that `top` does not have below it: `XB9/mid` (no `XB9` in `top`), `XB9/M1` of "
          "`*|NET a` (no `XB9` in `top`): the blocks give no parasitics, and HSPICE does not "
          "expand the `*|NET` block that holds such a record (HSPICE: \"netlist missing "
          "instance\"): its net gets none of the R and C of the block, only the total "
          "capacitance of its `*|NET` line as one capacitor");
    CHECK(diags[1].message ==
          "1 `*|I` record of `top.dspf` names a pin that is no terminal of the element "
          "(HSPICE's default terminal names of `.option BA_TERMINAL`, or a port of an `X` "
          "line): `XB0/XI0/MN1:Q` (a mosfet): the pins are not matched. HSPICE expands the net "
          "all the same, with no message");
}

} // namespace

int main() {
    test_cut_after_whole_lines();
    test_lines_numbers_and_offsets();
    test_lone_cr_file_in_chunks();
    test_no_line_end_is_an_error();
    test_a_missing_file();
    test_kinds_and_records();
    test_rc_values();
    test_edges_of_blocks();
    test_picks_parasitics_in_any_order();
    test_kept_text();
    test_a_block_too_large();
    test_records_past_the_limit_are_counted();
    test_records_after_an_overflow_are_counted();
    test_a_scan_of_one_block();
    test_stamp_sees_another_size();
    test_is_dspf_file();
    test_default_terminals();
    test_misses_cap_examples();
    test_one_diagnostic_per_reason();
    return test_result("dspf tests");
}
