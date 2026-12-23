// The analyses of a deck: what the parser reads of `.op`, `.dc`, `.ac` and
// `.tran`, and the lines it keeps as written. The forms are those of the HSPICE
// reference manual (Commands and Control Options), and of real decks.
#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

#include "spice/levels.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "temp_folder.h"

using namespace spice;

namespace {

using std::string;

struct Parsed {
    Deck deck;
    const SourceFile& file() const { return *deck.files[deck.top_files[0]]; }
    const Scope& root() const { return file().root; }
    string text(Span span) const { return string(text_of(file().text, span)); }
};

Parsed parse(const string& text) {
    TempFolder folder;
    Parsed parsed;
    parsed.deck = parse_deck({folder.write("deck.sp", "* test\n" + text + "\n").string()});
    return parsed;
}

const char* sweep_name(Sweep::Kind kind) {
    switch (kind) {
    case Sweep::Kind::Step: return "step";
    case Sweep::Kind::Lin: return "lin";
    case Sweep::Kind::Dec: return "dec";
    case Sweep::Kind::Oct: return "oct";
    case Sweep::Kind::Points: return "points";
    case Sweep::Kind::Data: return "data";
    case Sweep::Kind::Monte: return "monte";
    case Sweep::Kind::Runs: return "runs";
    case Sweep::Kind::Optimize: return "optimize";
    }
    return "?";
}

const char* analysis_name(Analysis::Kind kind) {
    switch (kind) {
    case Analysis::Kind::Op: return "op";
    case Analysis::Kind::Dc: return "dc";
    case Analysis::Kind::Ac: return "ac";
    case Analysis::Kind::Tran: return "tran";
    case Analysis::Kind::Temp: return "temp";
    }
    return "?";
}

// An analysis as text: its values, its parameters, `uic`, and after each `|`
// one sweep, `kind name values`
string shown(const Parsed& p, const Analysis& a) {
    string out = analysis_name(a.kind);
    auto value = [&](const Value& v) { out += " " + p.text(v.written()); };
    auto params = [&](const std::vector<KeyValue>& list) {
        for (const KeyValue& kv : list) {
            out += " " + p.text(kv.key) + "=" + p.text(kv.value.written());
        }
    };
    for (const Value& v : a.values) value(v);
    params(a.params);
    if (a.uic) out += " uic";
    for (const Sweep& sweep : a.sweeps) {
        out += string(" | ") + sweep_name(sweep.kind);
        if (sweep.name.is_set()) out += " " + p.text(sweep.name);
        for (const Value& v : sweep.values) value(v);
        params(sweep.params);
    }
    return out;
}

// The one analysis of `line`, which reads without a diagnostic
string read(const string& line) {
    const Parsed p = parse(line);
    if (!p.root().diagnostics.empty()) return "diagnostic: " + p.root().diagnostics[0].message;
    if (!p.root().commands.empty()) return "kept as a command";
    if (p.root().analyses.size() != 1) return "not one analysis";
    return shown(p, p.root().analyses[0]);
}

using Cases = std::vector<std::pair<string, string>>; // a line, and what it reads as

} // namespace

TEST(ParsedAnalysis, Tran) {
    const Cases cases = {
        {".tran 1n 10n", "tran 1n 10n"},
        {".TRAN 0.1NS 5.0NS", "tran 0.1NS 5.0NS"},
        {".tran 1n '2*tp'", "tran 1n '2*tp'"},
        {".tran 1n tp", "tran 1n tp"},
        // more pairs of step and stop, or the start and the largest step
        {".tran 1n 10n 5n 50n 10n 100n", "tran 1n 10n 5n 50n 10n 100n"},
        {".tran 0.05ns 200ns 0 0.2ns", "tran 0.05ns 200ns 0 0.2ns"},
        {".tran 1n 10n 2n", "tran 1n 10n 2n"},
        {".tran 1n 10n uic", "tran 1n 10n uic"},
        {".tran 1n 10n START = 2n UIC", "tran 1n 10n START=2n uic"},
        {".tran 1n 10n runlvl=(0 4 5n 6)", "tran 1n 10n runlvl=(0 4 5n 6)"},
        {".tran 1n 10n delmax=0.5n", "tran 1n 10n delmax=0.5n"},
        // `step=` and `stop=` are the two numbers, by their places (`tran_stop_step`)
        {".tran step=1n stop='2*tp'", "tran 1n '2*tp'"},
        {".tran stop=10n step=1n start=0n uic", "tran 10n 1n start=0n uic"},
        // `+` lines and comments
        {".tran 1n\n* note\n+ 10n $ note\n+ uic", "tran 1n 10n uic"},
        {".tran 1n 10n $sweep k 1 3 1", "tran 1n 10n"},
        {".tran 1n 10n *(sweep k 1 3 1)", "tran 1n 10n"},
    };
    for (const auto& [line, want] : cases) EXPECT_EQ(read(line), want) << line;
}

TEST(ParsedAnalysis, SweepOfTran) {
    const Cases cases = {
        {".tran 1n 10n sweep k 1 3 1", "tran 1n 10n | step k 1 3 1"},
        {".tran 1n 10n (sweep k 1 3 1)", "tran 1n 10n | step k 1 3 1"},
        {".tran 1n 10n SWEEP delay -150p 150p dt", "tran 1n 10n | step delay -150p 150p dt"},
        // the values are taken by their places (`dc_keys_order`)
        {".tran 1n 10n sweep k stop=3 start=1 step=1", "tran 1n 10n | step k 3 1 1"},
        {".tran 1n 10n sweep k lin 5 1 3", "tran 1n 10n | lin k 5 1 3"},
        {".tran 1n 10n sweep temp poi 2 25 85", "tran 1n 10n | points temp 25 85"},
        {".tran 1n 10n uic sweep data=d1", "tran 1n 10n uic | data d1"},
        {".tran data=d1", "tran | data d1"},
        {".tran data=d1 sweep k 1 3 1", "tran | data d1 | step k 1 3 1"},
        {".tran 1n 10n sweep monte=10", "tran 1n 10n | monte 10"},
        {".tran 1n 10n sweep monte=mc_num", "tran 1n 10n | monte mc_num"},
        {".tran 1n 10n start=0n SWEEP MONTE=8 FIRSTRUN =3",
         "tran 1n 10n start=0n | monte 8 FIRSTRUN=3"},
        // the first and the last run of each range
        {".tran 1n 10n sweep monte=list(2:2)", "tran 1n 10n | runs 2 2"},
        {".tran 1n 10n sweep monte=list (1:3 7, 9:12)", "tran 1n 10n | runs 1 3 7 7 9 12"},
        {".tran 1n 10n sweep monte=list 5", "tran 1n 10n | runs 5 5"},
        {".tran 1n 10n sweep optimize=o1 results=r1 model=m1",
         "tran 1n 10n | optimize o1 results=r1 model=m1"},
        {".tran data=d1 optimize=o1 results=r1 model=m1",
         "tran | data d1 | optimize o1 results=r1 model=m1"},
    };
    for (const auto& [line, want] : cases) EXPECT_EQ(read(line), want) << line;
}

TEST(ParsedAnalysis, Dc) {
    const Cases cases = {
        {".DC VPL -5MV 5MV 0.1MV", "dc | step VPL -5MV 5MV 0.1MV"},
        {".dc temp -40 125 5", "dc | step temp -40 125 5"},
        // the first variable is the inner loop
        {".dc vds 0 'vmax' dv vgs 0 0.75 0.1", "dc | step vds 0 'vmax' dv | step vgs 0 0.75 0.1"},
        {".dc vin 0 1 0.1 sweep rval poi 2 1k 3k", "dc | step vin 0 1 0.1 | points rval 1k 3k"},
        {".dc v1 start=0 stop=1 step=0.1 p 0 1 0.5", "dc | step v1 0 1 0.1 | step p 0 1 0.5"},
        {".dc v1 lin 11 0 1 p dec 3 1k 3k", "dc | lin v1 11 0 1 | dec p 3 1k 3k"},
        {".dc v1 oct 2 1 4 p 1 3 1", "dc | oct v1 2 1 4 | step p 1 3 1"},
        {".dc v1 poi 3 (0,0.5,1) p poi 2 1 2", "dc | points v1 0 0.5 1 | points p 1 2"},
        {".dc data=d1", "dc | data d1"},
        {".dc v1 0 1 0.1 data=d1", "dc | step v1 0 1 0.1 | data d1"},
        {".dc v1 0 1 0.1 sweep data=d1", "dc | step v1 0 1 0.1 | data d1"},
        {".dc monte=10", "dc | monte 10"},
        {".dc v1 0 1 1 monte=10 foo=3", "dc | step v1 0 1 1 | monte 10 foo=3"},
        {".dc data=d1 optimize=o1 results=r1 model=m1",
         "dc | data d1 | optimize o1 results=r1 model=m1"},
    };
    for (const auto& [line, want] : cases) EXPECT_EQ(read(line), want) << line;
}

TEST(ParsedAnalysis, Ac) {
    const Cases cases = {
        {".AC DEC 10 1k 1Meg", "ac | dec 10 1k 1Meg"},
        {".ac lin 61 5.0G 15.0G", "ac | lin 61 5.0G 15.0G"},
        {".ac oct 5 1 fmax", "ac | oct 5 1 fmax"},
        {".ac poi 2 1k 2k", "ac | points 1k 2k"},
        {".ac data=d1", "ac | data d1"},
        {".ac dec 10 1k 1meg sweep cval poi 2 1n 2n", "ac | dec 10 1k 1meg | points cval 1n 2n"},
        {".ac dec 10 1k 1meg sweep v_fz 0 ps 0.1", "ac | dec 10 1k 1meg | step v_fz 0 ps 0.1"},
        {".AC DEC 10 1k 1meg *SWEEP length POI 4 (5,10,15,20)", "ac | dec 10 1k 1meg"},
    };
    for (const auto& [line, want] : cases) EXPECT_EQ(read(line), want) << line;
}

// The words that say what to print are not kept apart: only the times
TEST(ParsedAnalysis, Op) {
    const Cases cases = {
        {".op", "op"},
        {".OP * note", "op"},
        {".op voltage 1", "op 1"},
        {".OP .5NS CUR 10NS VOL 17.5NS 20NS 25NS", "op .5NS 10NS 17.5NS 20NS 25NS"},
        {".op 'tp/2' interpolation", "op 'tp/2'"},
    };
    for (const auto& [line, want] : cases) EXPECT_EQ(read(line), want) << line;
}

// Decks `t_*` of golden/NOTES.md, `temp_*` of scripts/hspice_kit/analyses. A word that starts
// with a number is that number, as on every line.
TEST(ParsedAnalysis, Temp) {
    const Cases cases = {
        {".temp 85 125", "temp 85 125"},
        {".temp = '2*10' 30", "temp '2*10' 30"},
        {".temp=25", "temp 25"},
        {".temp 50,75", "temp 50 75"},
        {".temp 50, 75", "temp 50 75"},
        {".temp 50,", "temp 50"},
        {".temp 50$room", "temp 50"},
        {".temp 50 $room", "temp 50"},
        {".temp t$1 2", "temp t$1 2"},
        {".temp \"50\"", "temp \"50\""},
        {".temp 25\n+ 50", "temp 25 50"},
        {".temp 125;", "temp 125;"},
        {".temp -40 2*t", "temp -40 2*t"},
        // `.te` and `.temperature` are `.temp`
        {".temperature 30", "temp 30"},
    };
    for (const auto& [line, want] : cases) EXPECT_EQ(read(line), want) << line;
    const Parsed p = parse(".temp 125; 4k7");
    ASSERT_EQ(p.root().analyses.size(), 1u);
    ASSERT_EQ(p.root().analyses[0].values.size(), 2u);
    EXPECT_EQ(p.root().analyses[0].values[0].as_number(), 125.0);
    EXPECT_EQ(p.root().analyses[0].values[1].as_number(), 4000.0);
}

// HSPICE stops at a line that is none of these forms: an error at the text that does not
// read. The decks are in scripts/hspice_kit/analyses.
TEST(ParsedAnalysis, ALineThatDoesNotRead) {
    const Cases cases = {
        {".tran", ""},                                    // tran_none
        {".tran 1n", ""},                                 // rn_tran_one
        {".tran 1n 10n sweep", "sweep"},                  // dc_sweep_alone
        {".tran 1n 10n sweep k 1 3", "sweep k 1 3"},
        {".tran 1n 10n k 1 3 1 sweep", "sweep"},
        {".tran start=2n 1n 5n", "1n 5n"},                // tran_start_first
        {".tran 1n 4n start=2n 2n 10n", "2n 10n"},        // tran_start_middle
        {".tran 1n 4n uic 2n 10n", "2n 10n"},             // tran_uic_middle
        {".tran uic 1n 3n", "1n 3n"},                     // tran_uic_first
        {".tran 1n 5n uic start=2n", "start=2n"},         // tran_uic_start
        {".tran 1n 2n sweep k 1 2 1 uic", "uic"},         // tran_uic_last
        {".tran 1n stop=5n", ""},                         // tran_key_second
        {".tran 1n 3n uic=2", "=2"},                      // tran_uic_value
        {".tran tstep=1n tstop=5n", ""},                  // tran_tstep
        {".tran 1n 10n runlvl=5", "runlvl=5"},            // tran_runlvl_one, tran_runlvl
        {".tran 1n 10n tempvec=(0 25 5n)", "tempvec=(0 25 5n)"},
        {".tran 1n 2n sweep k 1 2 1 sweep q 1 2 1", "sweep q 1 2 1"}, // tran_two_sweeps
        {".dc", ""},                                      // dc_none
        {".dc v1 0 1", "v1 0 1"},                         // rn_dc_short
        {".dc 5 0 1 0.1", "5 0 1 0.1"},
        {".dc param p1 3 29 1", "1"},                     // rn_dc_param
        {".dc r1 rmod(rsh) 1 100 5", "5"},                // dc_resistor_value
        {".dc v1 poi 3 1 2", "v1 poi 3 1 2"},             // dc_poi_fewer
        {".dc v1 start=1 2 0.5", "v1 start=1 2 0.5"},     // dc_key_first
        {".dc v1 1 stop=2 0.5", "v1 1 stop=2 0.5"},       // dc_key_second
        {".dc source=v1 start=1 stop=2 step=1", "source=v1 start=1 stop=2 step=1"},
        {".dc v1 1 2 1 v2 5 6 1 v3 1 2 1", "v3 1 2 1"},   // dc_three
        {".dc v1 0 1 0.1 v2 0 1 0.5 sweep temp poi 2 25 85", "sweep temp poi 2 25 85"},
        {".ac", ""},                                      // ac_none
        {".ac 1k", "1k"},                                 // rn_ac_one
        {".ac dec 10 1k", "dec 10 1k"},                   // ac_three
        {".ac dec 10 1k 1meg temp 25 85 10", "temp 25 85 10"}, // ac_no_word
        {".ac nsteps=3 start=1k stop=100k", "nsteps=3 start=1k stop=100k"},
        {".op guess=0", "=0"},                            // op_guess
        {".temp", ""},                                    // temp_none
        {".temp (50 75)", "(50 75)"},                     // temp_parens_two
        {".temp 50 k=3", "=3"},                           // temp_key
    };
    for (const auto& [line, rest] : cases) {
        const Parsed p = parse(line + "\nr1 a b 1");
        EXPECT_TRUE(p.root().analyses.empty()) << line;
        EXPECT_TRUE(p.root().commands.empty()) << line;
        ASSERT_EQ(p.root().diagnostics.size(), 1u) << line;
        const Diagnostic& d = p.root().diagnostics[0];
        EXPECT_STREQ(kind_name(d.kind), "unread_analysis") << line;
        EXPECT_FALSE(d.is_warning()) << line;
        const std::size_t end = ("* test\n" + line).size();
        EXPECT_EQ(p.file().text.substr(d.at.start, end - d.at.start), rest) << line;
        EXPECT_EQ(p.root().resistors.size(), 1u) << line;
    }
}

// `{...}` is a value that HSPICE rejects, as in any other statement
TEST(ParsedAnalysis, Braces) {
    Parsed p = parse(".tran 1n {tp}");
    ASSERT_EQ(p.root().analyses.size(), 1u);
    EXPECT_EQ(shown(p, p.root().analyses[0]), "tran 1n {tp}");
    ASSERT_EQ(p.root().diagnostics.size(), 1u);
    EXPECT_STREQ(kind_name(p.root().diagnostics[0].kind), "braces");
    EXPECT_EQ(p.text(p.root().diagnostics[0].at), "{tp}");

    p = parse(".dc {{sweep}}");
    EXPECT_TRUE(p.root().analyses.empty());
    ASSERT_EQ(p.root().diagnostics.size(), 1u);
    EXPECT_STREQ(kind_name(p.root().diagnostics[0].kind), "braces");
}

// HSPICE stops at a `.tran` in a body that has an element, and ignores a `.temp` there
// (`tran_in_body`, `dc_in_body`, `temp_in_body`)
TEST(ParsedAnalysis, InABodyItRunsNothing) {
    const Parsed p = parse(".subckt s a\nr1 a 0 1\n.tran 1n 3n\n.if (1)\n.temp 75\n.endif\n.ends\n"
                           ".temp 50");
    const Netlist netlist = build_netlist(p.deck);
    ASSERT_EQ(netlist.top.subckts.size(), 1u);
    EXPECT_TRUE(netlist.top.subckts[0].body.analyses.empty());
    EXPECT_EQ(netlist.top.analyses.size(), 1u);
    ASSERT_EQ(netlist.diagnostics.size(), 2u);
    EXPECT_STREQ(kind_name(netlist.diagnostics[0].diagnostic.kind), "analysis_in_subckt");
    EXPECT_FALSE(netlist.diagnostics[0].diagnostic.is_warning());
    EXPECT_EQ(netlist.diagnostics[0].diagnostic.pos.line, 4u);
    EXPECT_STREQ(kind_name(netlist.diagnostics[1].diagnostic.kind), "temp_in_subckt");
    EXPECT_TRUE(netlist.diagnostics[1].diagnostic.is_warning());
    EXPECT_EQ(top_level(netlist).scope.get("temper").value, 50.0);
}

TEST(ParsedAnalysis, IsInTheNetlistInItsPlace) {
    const Parsed p = parse(".tran 1n 10n\n.if (1)\n.dc v1 0 1 0.1\n.endif\n.op\n.alter\n"
                           ".ac dec 10 1 1k");
    const Netlist netlist = build_netlist(p.deck);
    ASSERT_EQ(netlist.top.analyses.size(), 2u);
    EXPECT_EQ(netlist.top.analyses[0]->kind, Analysis::Kind::Tran);
    EXPECT_EQ(netlist.top.analyses[1]->kind, Analysis::Kind::Op);
    ASSERT_EQ(netlist.top.blocks.size(), 1u);
    EXPECT_EQ(netlist.top.blocks[0].at.analyses, 1u);
    ASSERT_EQ(netlist.top.blocks[0].branches[0].level.analyses.size(), 1u);
    EXPECT_EQ(netlist.top.blocks[0].branches[0].level.analyses[0]->kind, Analysis::Kind::Dc);
    ASSERT_EQ(netlist.alters.size(), 1u);
    ASSERT_EQ(netlist.alters[0].analyses.size(), 1u);
    EXPECT_EQ(netlist.alters[0].analyses[0]->kind, Analysis::Kind::Ac);
}
