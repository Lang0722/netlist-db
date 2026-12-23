// DSPF files through the queries: the included form and `.option sim_dspf`,
// and hierarchical DSPF names.
#include <gtest/gtest.h>

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "query_kit.h"

using namespace query_kit;
using std::string;

namespace {

NetInfo info(const Net& net, const string& scope, const string& name, NetView view) {
    const Reply<NetInfo> reply = net.net_info(scope, name, view, all_page());
    EXPECT_TRUE(reply.ok) << "net_info(" << scope << ", " << name << "): " << reply.error.message;
    return reply.answer;
}

NetInfo logical(const Net& net, const string& scope, const string& name) {
    return info(net, scope, name, NetView::Logical);
}

// The `extra.nets` of a golden case
Json golden_nets(const string& name) { return expected(name)["extra"]["nets"]; }

// `p` matches the golden numbers of one net
void check_sums(const Parasitics& p, const Json& want) {
    EXPECT_TRUE(p.has_total_cap &&
                close_rel(p.total_cap, want["total_cap"].number().value_or(-1), 1e-9))
        << p.total_cap;
    EXPECT_EQ(p.r_count, want["r_count"].natural());
    EXPECT_TRUE(p.has_r_sum && close_rel(p.r_sum, want["r_sum"].number().value_or(-1), 1e-9))
        << p.r_sum;
    EXPECT_EQ(p.c_count, want["c_count"].natural());
    EXPECT_TRUE(p.has_c_sum && close_rel(p.c_sum, want["c_sum"].number().value_or(-1), 1e-9))
        << p.c_sum;
    EXPECT_EQ(std::uint64_t{p.pins}, want["pins"].natural());
}

// The DSPF of the golden cases, as a file of its own
string inv_dspf() { return read_file(repo("golden/cases/dspf_backannot/inv.dspf")); }

const char* const kIncludeInv =
    "* t\n.include 'inv.dspf'\n.model nch nmos level=1\n.model pch pmos level=1\nxi in out vdd 0 "
    "inv\nvdd vdd 0 1\nvin in 0 0.5\n.end\n";

const char* const kPre =
    "* pre-layout\n{option}\n.model nch nmos level=1\n.model pch pmos level=1\n"
    ".subckt inv A Y VDD VSS\nMN1 Y A VSS VSS nch W=1u L=0.1u\nMP1 Y A VDD VDD pch W=2u "
    "L=0.1u\n.ends\n"
    "xi in out vdd 0 inv\nxj out o2 vdd 0 inv\nvdd vdd 0 1\nvin in 0 0.5\n.end\n";

Net backannot(const TempFolder& folder, const string& name, const string& option) {
    return load(write_deck(
        folder, name, {{"main.sp", replaced(kPre, "{option}", option)}, {"inv.dspf", inv_dspf()}}));
}

// A file of `tests/decks/dspf_hier/`: a StarRC-style flat extraction of
// `top` (`top` -> `buf` x2 -> `inv` x2) whose names are paths (`XB0/mid`,
// `XB0/XI0/MN1:G`), back-annotated on the pre-layout hierarchy (`pre.sp`)
// and included as the netlist of `top` (`post.sp`). The kit
// `scripts/hspice_kit/dspf_hier/` asked HSPICE about such names
// (`golden/NOTES.md`, Findings, DSPF), and the tests that name its decks
// load them (`kit_deck`).
string hier_path(const string& name) { return repo("tests/decks/dspf_hier/" + name); }
string hier_file(const string& name) { return read_file(hier_path(name)); }

using Edit = std::function<string(string)>;
string same(string text) { return text; }

// `deck` (`pre.sp` or `post.sp`) with `edit` applied, and `top.dspf` with
// `edit_dspf` applied
Net hier_deck(const TempFolder& folder, const string& name, const string& deck, const Edit& edit,
              const Edit& edit_dspf) {
    return load(write_deck(
        folder, name,
        {{deck, edit(hier_file(deck))}, {"top.dspf", edit_dspf(hier_file("top.dspf"))}}));
}

Net hier_pre(const TempFolder& folder, const string& name, const Edit& edit,
             const Edit& edit_dspf) {
    return hier_deck(folder, name, "pre.sp", edit, edit_dspf);
}

Net hier_post(const TempFolder& folder, const string& name, const Edit& edit,
              const Edit& edit_dspf) {
    return hier_deck(folder, name, "post.sp", edit, edit_dspf);
}

// The deck `name` of the kit `scripts/hspice_kit/dspf_hier`, run in HSPICE
// P-2019.06 (its listing is `hspice.lis` next to it)
Net kit_deck(const string& name) {
    return load(repo("scripts/hspice_kit/dspf_hier/" + name + "/deck.sp"));
}

// The parasitics of a net
std::optional<Parasitics> par(const Net& net, const string& scope, const string& name) {
    const NetInfo i = logical(net, scope, name);
    return opt(i.has_parasitics, i.parasitics);
}

// The parasitics of a net that must have them
Parasitics par_of(const Net& net, const string& scope, const string& name) {
    const std::optional<Parasitics> p = par(net, scope, name);
    EXPECT_TRUE(p.has_value()) << scope << " " << name << ": no parasitics";
    return p.value_or(Parasitics());
}

using Located = std::pair<std::optional<string>, std::optional<string>>;
const Located kHere = {std::nullopt, std::nullopt};

// The block name and the level of `p`
Located located(const Parasitics& p) {
    return {opt(p.from_other_level, p.dspf_net), opt(p.from_other_level, p.dspf_scope)};
}

Located at(const string& block, const string& level) { return {block, level}; }

// The first DSPF file of the summary
DspfFile first_dspf(const Net& net) {
    const Summary s = net.summary();
    EXPECT_FALSE(s.dspf.empty()) << "no DSPF file";
    return s.dspf.empty() ? DspfFile() : s.dspf[0];
}

// The codes of the DSPF diagnostics, in order
std::vector<string> codes(const Net& net) {
    std::vector<string> out;
    for (const DiagnosticRow& d : all_diags(net)) {
        if (starts_with(d.code, "dspf")) out.push_back(d.code);
    }
    return out;
}

bool has_code(const Net& net, const string& code) { return !with_code(net, code).empty(); }

DiagnosticRow diag_of(const Net& net, const string& code) {
    const std::vector<DiagnosticRow> found = with_code(net, code);
    EXPECT_FALSE(found.empty()) << "no " << code << ": " << shown(all_diags(net));
    return found.empty() ? DiagnosticRow() : found[0];
}

string diag_text(const Net& net, const string& code) { return diag_of(net, code).message; }

// What HSPICE writes for a block that it does not expand: no R, and the
// total capacitance of the `*|NET` line as one capacitor
void expect_not_expanded(const Parasitics& p, const string& block, double total_cap) {
    EXPECT_EQ(p.r_count, 0u);
    EXPECT_EQ(opt(p.has_r_sum, p.r_sum), 0.0);
    EXPECT_EQ(p.c_count, 1u);
    EXPECT_TRUE(p.has_c_sum && close_rel(p.c_sum, total_cap, 1e-9)) << p.c_sum;
    const string not_expanded = "HSPICE does not expand the `*|NET " + block +
                                "` block of `top.dspf`: a `*|I` record of it names an element "
                                "that is not there";
    EXPECT_TRUE(std::any_of(p.caveats.begin(), p.caveats.end(), [&](const string& c) {
        return starts_with(c, not_expanded);
    })) << joined(p.caveats);
}

using Row = std::tuple<string, string, string>;
using PinRow = std::tuple<string, string, string>;

std::vector<PinRow> pin_rows(const std::vector<PinNet>& pins) {
    std::vector<PinRow> out;
    for (const PinNet& p : pins)
        out.emplace_back(p.role, p.net, p.joined_net);
    return out;
}

// Every field of `p`, to compare two answers
auto fields(const Parasitics& p) {
    return std::make_tuple(p.file, p.has_total_cap, p.total_cap, p.r_count, p.has_r_sum, p.r_sum,
                           p.c_count, p.has_c_sum, p.c_sum, p.pins, p.caveats, p.from_other_level,
                           p.dspf_net, p.dspf_scope);
}

const std::vector<string> kInvs = {"xtop.xb0.xi0", "xtop.xb0.xi1", "xtop.xb1.xi0", "xtop.xb1.xi1"};

} // namespace

TEST(QueryDspf, LogicalNet) {
    // golden `dspf_included`: the DSPF is the netlist itself
    Net net = load(repo("golden/cases/dspf_included/deck.sp"));
    const NetInfo a = logical(net, "xi", "A");
    // `MN1 MN1:D MN1:G ...`: the gate is on `MN1:G`, a pin node of net `A`
    EXPECT_EQ(pins(a), (Pairs{{"mn1", "g"}, {"mp1", "g"}}));
    EXPECT_TRUE(a.is_port);
    EXPECT_EQ(a.total, 2u);
    for (const Conn& c : a.connections.items)
        EXPECT_EQ(c.node, "");
    EXPECT_EQ(pins(logical(net, "xi", "y")), (Pairs{{"mn1", "d"}, {"mp1", "d"}}));
    // a sub-node or a pin node answers for its net
    for (const char* node : {"A:1", "mn1:g", "MP1:G"}) {
        const NetInfo n = logical(net, "xi", node);
        EXPECT_EQ(n.net, "A") << node;
        EXPECT_EQ(pins(n), pins(a)) << node;
        EXPECT_TRUE(any_holds(n.caveats, "DSPF")) << joined(n.caveats);
    }
    // the parasitic capacitors are not pins of `VSS` in the logical view
    EXPECT_EQ(pins(logical(net, "xi", "vss")), (Pairs{{"mn1", "s"}, {"mn1", "b"}}));
    // the top level does not change
    const NetInfo top = logical(net, "", "in");
    EXPECT_EQ(pins(top), (Pairs{{"xi", "A"}, {"vin", "1"}}));
    EXPECT_FALSE(top.has_parasitics);
}

TEST(QueryDspf, ParasiticSums) {
    Net net = load(repo("golden/cases/dspf_included/deck.sp"));
    const Json want = golden_nets("dspf_included");
    for (const auto& [name, key] : std::vector<std::pair<string, string>>{{"A", "a"}, {"Y", "y"}}) {
        check_sums(par_of(net, "xi", name), want[key]);
    }
    // a net with no `*|NET` block has none
    EXPECT_FALSE(par(net, "xi", "vdd"));
}

TEST(QueryDspf, NotInDeviceTotals) {
    const Json golden = expected("dspf_included");
    Net net = load(repo("golden/cases/dspf_included/deck.sp"));
    const Summary s = net.summary();
    ASSERT_TRUE(s.has_expanded);
    const std::uint64_t parasitic_r = golden["extra"]["parasitic_resistors"].natural().value_or(0);
    const std::uint64_t parasitic_c = golden["extra"]["parasitic_capacitors"].natural().value_or(0);
    EXPECT_EQ(total_of(s.expanded_devices, "resistor"),
              golden["totals"]["resistors"].natural().value_or(0) - parasitic_r);
    EXPECT_FALSE(total_of(s.expanded_devices, "capacitor"));
    EXPECT_EQ(total_of(s.expanded_devices, "mosfet"), 2u);
    EXPECT_EQ(total_of(s.expanded_parasitics, "resistor"), parasitic_r);
    EXPECT_EQ(total_of(s.expanded_parasitics, "capacitor"), parasitic_c);
    ASSERT_EQ(s.dspf.size(), 1u);
    const DspfFile& f = s.dspf[0];
    EXPECT_EQ(f.mode, "included");
    EXPECT_EQ(f.subckt, "inv");
    EXPECT_EQ(std::make_tuple(f.nets, f.resistors, f.capacitors), std::make_tuple(2u, 5u, 3u));
    // the subckt lists its devices without the parasitics
    const SubcktInfo inv = net.subckt_info("inv", all_page()).get();
    std::vector<std::pair<string, std::size_t>> types;
    for (const DeviceGroup& g : inv.devices_by_type)
        types.emplace_back(g.type, g.count);
    EXPECT_EQ(types, (std::vector<std::pair<string, std::size_t>>{{"mosfet", 2}}));
    ASSERT_TRUE(inv.has_parasitics);
    EXPECT_EQ(
        std::make_tuple(inv.parasitics.nets, inv.parasitics.resistors, inv.parasitics.capacitors),
        std::make_tuple(2u, 5u, 3u));
    EXPECT_EQ(inv.elements.total, 2u);
    const Paged<SubcktRow> rows = net.list_subckts("", SubcktSort::Name, all_page()).get();
    ASSERT_FALSE(rows.items.empty());
    EXPECT_EQ(rows.items[0].devices, 2u);
}

TEST(QueryDspf, ThroughInclude) {
    TempFolder folder;
    Net net =
        load(write_deck(folder, "include", {{"main.sp", kIncludeInv}, {"inv.dspf", inv_dspf()}}));
    const NetInfo a = logical(net, "xi", "a");
    EXPECT_EQ(pins(a), (Pairs{{"mn1", "g"}, {"mp1", "g"}}));
    EXPECT_TRUE(a.has_parasitics);
    check_sums(a.parasitics, golden_nets("dspf_included")["a"]);
    const Summary s = net.summary();
    EXPECT_TRUE(s.has_expanded);
    EXPECT_FALSE(total_of(s.expanded_devices, "resistor"));
}

TEST(QueryDspf, HeaderAfterFirstLine) {
    // a `*|DSPF` line after line 1 still makes the file a DSPF
    TempFolder folder;
    Net net =
        load(write_deck(folder, "header_line2",
                        {{"main.sp", kIncludeInv}, {"inv.dspf", "* extracted\n" + inv_dspf()}}));
    EXPECT_EQ(net.summary().dspf.size(), 1u);
}

TEST(QueryDspf, Backannot) {
    // golden `dspf_backannot`: `.option sim_dspf="inv inv.dspf"`
    Net net = load(repo("golden/cases/dspf_backannot/deck.sp"));
    const Json want = golden_nets("dspf_included");
    const NetInfo a = logical(net, "xi", "A");
    EXPECT_EQ(pins(a), (Pairs{{"mn1", "g"}, {"mp1", "g"}}));
    EXPECT_TRUE(a.has_parasitics);
    check_sums(a.parasitics, want["a"]);
    check_sums(par_of(net, "xi", "y"), want["y"]);
    EXPECT_FALSE(par(net, "", "in"));
    const Summary s = net.summary();
    ASSERT_EQ(s.dspf.size(), 1u);
    const DspfFile& f = s.dspf[0];
    EXPECT_EQ(f.mode, "sim_dspf");
    EXPECT_EQ(f.scope, "inv");
    EXPECT_EQ(std::make_tuple(f.nets, f.resistors, f.capacitors, f.unmatched_nets),
              std::make_tuple(2u, 5u, 3u, 0u));
    // the DSPF devices are not devices of the netlist
    ASSERT_TRUE(s.has_expanded);
    EXPECT_EQ(total_of(s.expanded_devices, "resistor"), 2u);
    EXPECT_FALSE(total_of(s.expanded_devices, "capacitor"));
    EXPECT_TRUE(s.expanded_parasitics.empty());
    EXPECT_TRUE(codes(net).empty()) << shown(all_diags(net));
}

TEST(QueryDspf, BackannotScopes) {
    TempFolder folder;
    // a subckt name: every instance of it
    Net net = backannot(folder, "by_subckt", ".option sim_dspf=\"inv inv.dspf\"");
    EXPECT_TRUE(par(net, "xj", "a"));
    // without `.option sim_dspf_rail=on`, a caveat (golden `dspf_backannot`);
    // with it, none
    auto rail = [](const Net& n) {
        return any_holds(par_of(n, "xj", "a").caveats, "sim_dspf_rail");
    };
    EXPECT_TRUE(rail(net));
    net = backannot(folder, "by_subckt_rail", ".option sim_dspf=\"inv inv.dspf\" sim_dspf_rail=on");
    EXPECT_FALSE(rail(net));
    // an instance name: that instance only
    net = backannot(folder, "by_instance", ".option sim_dspf=\"XI inv.dspf\"");
    EXPECT_TRUE(par(net, "xi", "a"));
    EXPECT_FALSE(par(net, "xj", "a"));
    EXPECT_EQ(first_dspf(net).subckt, "inv");
    // no scope: the top level, which has no net `A` or `Y`
    net = backannot(folder, "no_scope", ".option sim_dspf=\"inv.dspf\"");
    EXPECT_FALSE(par(net, "xi", "a"));
    EXPECT_EQ(first_dspf(net).unmatched_nets, 2u);
    EXPECT_TRUE(has_code(net, "dspf_net_unmatched"));
    // a scope that names nothing (HSPICE: "Wrong instance or subckt name")
    net = backannot(folder, "bad_scope", ".option sim_dspf=\"@inv inv.dspf\"");
    EXPECT_TRUE(has_code(net, "dspf_scope_unknown")) << shown(all_diags(net));
    // a file that is not there
    net = backannot(folder, "missing", ".option sim_dspf=\"inv nosuch.dspf\"");
    EXPECT_TRUE(has_code(net, "dspf_file_missing")) << shown(all_diags(net));
    EXPECT_TRUE(net.summary().dspf.empty());
}

TEST(QueryDspf, PhysicalViewPages) {
    Net net = load(repo("golden/cases/dspf_included/deck.sp"));
    const NetInfo p1 = net.net_info("xi", "A", NetView::Physical, page_of_size(4)).get();
    // R1 R2 R3 C1 C2 and the gates, on `A`, `A:1`, `MN1:G`, `MP1:G`
    EXPECT_EQ(p1.total, 10u);
    EXPECT_EQ(opt(p1.connections.has_next, p1.connections.next_cursor), "4");
    std::vector<Row> got;
    for (const Conn& c : p1.connections.items)
        got.emplace_back(lower(c.element), c.pin_role, c.node);
    EXPECT_EQ(got,
              (std::vector<Row>{
                  {"r1", "1", "A"}, {"r1", "2", "A:1"}, {"r2", "1", "A:1"}, {"r2", "2", "MN1:G"}}));
    const NetInfo rest =
        net.net_info("xi", "A", NetView::Physical, page_after(50, p1.connections.next_cursor))
            .get();
    Pairs last;
    for (const Conn& c : rest.connections.items)
        last.emplace_back(lower(c.element), c.node);
    EXPECT_EQ(last, (Pairs{{"r3", "A:1"},
                           {"r3", "MP1:G"},
                           {"c1", "A:1"},
                           {"c2", "MN1:G"},
                           {"mn1", "MN1:G"},
                           {"mp1", "MP1:G"}}));
    // a sub-node: its own pins only
    EXPECT_EQ(pins(info(net, "xi", "a:1", NetView::Physical)),
              (Pairs{{"r1", "2"}, {"r2", "1"}, {"r3", "1"}, {"c1", "1"}}));
    // no DSPF: the node is the net
    for (const Conn& c : info(net, "", "in", NetView::Physical).connections.items) {
        EXPECT_EQ(c.node, "in");
    }
}

TEST(QueryDspf, TraceUsesLogicalNets) {
    Net net = load(repo("golden/cases/dspf_included/deck.sp"));
    const NetTrace up = net.trace_net("xi", "MN1:G", TraceDir::Up, 2, all_page()).get();
    Pairs to;
    for (const Hop& h : up.hops.items)
        to.emplace_back(h.from_net, h.to_net);
    EXPECT_EQ(to, (Pairs{{"A", "in"}}));
    const NetTrace down = net.trace_net("", "out", TraceDir::Down, 2, all_page()).get();
    ASSERT_FALSE(down.hops.items.empty());
    EXPECT_EQ(down.hops.items[0].to_net, "Y");
}

TEST(QueryDspf, HeaderAndBlocks) {
    // `<>` bus bits, a `*|NET` cap with a unit, `*+` continuation, an
    // instance section after the blocks, and a resistor value as `r=`
    const string dspf =
        "*|DSPF 1.0\n*|DIVIDER /\n*|DELIMITER :\n*|BUSBIT <>\n*|GROUND_NET 0\n"
        ".SUBCKT blk D<0> Q\n"
        "*|NET D<0> 0.02PF\n*|P (D<0> I 0 0 0)\n*|I (X1:A X1 A I 1e-16 0 0)\n*+ \n*|S (D<0>:1 0 "
        "0)\n"
        "R1 D<0> D<0>:1 r=4\nR2 D<0>:1 X1:A 6\nC1 D<0>:1 0 1f\n"
        "*|NET Q 0.01PF\n*|P (Q O 0 0 0)\n*|I (X1:Z X1 Z O 0 0 0)\nR3 X1:Z Q 2\n"
        "X1 X1:A X1:Z buf\n.ENDS\n";
    const string main = "* t\n.subckt buf a z\nrb a z 1k\n.ends\n.include 'blk.dspf'\nx0 n1 n2 "
                        "blk\nv1 n1 0 1\n.end\n";
    TempFolder folder;
    Net net = load(write_deck(folder, "header", {{"main.sp", main}, {"blk.dspf", dspf}}));
    const NetInfo d = logical(net, "x0", "d<0>");
    EXPECT_EQ(pins(d), (Pairs{{"x1", "a"}}));
    ASSERT_TRUE(d.has_parasitics);
    const Parasitics& p = d.parasitics;
    EXPECT_TRUE(p.has_total_cap && close_rel(p.total_cap, 0.02e-12, 1e-9));
    EXPECT_EQ(std::make_tuple(p.r_count, p.c_count, p.pins), std::make_tuple(2u, 1u, 2u));
    EXPECT_TRUE(p.has_r_sum && close_rel(p.r_sum, 10.0, 1e-9) && p.has_c_sum &&
                close_rel(p.c_sum, 1e-15, 1e-9));
    // the `X` line of the instance section is a device of the subckt
    const NetTrace t = net.trace_net("", "n1", TraceDir::Down, 3, all_page()).get();
    Pairs to;
    for (const Hop& h : t.hops.items)
        to.emplace_back(h.to_scope, h.to_net);
    EXPECT_EQ(to, (Pairs{{"x0", "D<0>"}, {"x0.x1", "a"}}));
    EXPECT_EQ(total_of(net.summary().expanded_devices, "resistor"), 1u);
}

TEST(QueryDspf, NetNamedOnlyInItsBlock) {
    // an internal net: no node is named `mid`, only `mid:1`, `mid:2` and pin
    // nodes
    const string dspf =
        "*|DSPF 1.0\n.SUBCKT two A Y VSS\n"
        "*|NET mid 3e-15\n*|I (M1:D M1 D B 0 0 0)\n*|I (M2:G M2 G I 0 0 0)\n*|S (mid:1 0 0)\n*|S "
        "(mid:2 0 0)\n"
        "R1 M1:D mid:1 1\nR2 mid:1 mid:2 2\nR3 mid:2 M2:G 3\nC1 mid:1 VSS 1f\n"
        "M1 M1:D A VSS VSS n\nM2 Y M2:G VSS VSS n\n.ENDS\n";
    const string main =
        "* t\n.model n nmos level=1\n.include 'two.dspf'\nx1 a y 0 two\nv1 a 0 1\n.end\n";
    TempFolder folder;
    Net net = load(write_deck(folder, "name_only", {{"main.sp", main}, {"two.dspf", dspf}}));
    const NetInfo mid = logical(net, "x1", "mid");
    EXPECT_EQ(mid.net, "mid");
    EXPECT_EQ(pins(mid), (Pairs{{"m1", "d"}, {"m2", "g"}}));
    ASSERT_TRUE(mid.has_parasitics);
    const Parasitics& p = mid.parasitics;
    EXPECT_EQ(std::make_tuple(p.r_count, p.c_count, p.pins), std::make_tuple(3u, 1u, 2u));
    EXPECT_TRUE(p.has_r_sum && close_rel(p.r_sum, 6.0, 1e-9));
    // a sub-node answers for `mid`, with its parasitics
    const NetInfo sub = logical(net, "x1", "MID:2");
    EXPECT_EQ(sub.net, "mid");
    EXPECT_TRUE(sub.has_parasitics);
    // the physical view of the net: every node of the block
    EXPECT_EQ(info(net, "x1", "mid", NetView::Physical).total, 9u);
}

// The ports of the first definition of a DSPF are nets of the file also
// when they go on on a `+` line, and when the definition is a `.MACRO`: a
// resistor to such a port is a device, not a parasitic of the block.
TEST(QueryDspf, PortsOfTheFirstDefinition) {
    TempFolder folder;
    for (const auto& [name, head, end] : std::vector<std::tuple<string, string, string>>{
             {"ports_plus", ".SUBCKT blk A\n+ B", ".ENDS"},
             {"ports_macro", ".MACRO blk A B", ".EOM"},
         }) {
        const string dspf = "*|DSPF 1.0\n" + head +
                            "\n*|NET A 1e-15\n*|P (A I 0 0 0)\nR1 A A:1 10\nRX A:1 B 5\nC1 A:1 0 "
                            "1f\n" +
                            end + "\n";
        const string main = "* t\n.include 'blk.dspf'\nxi in out blk\nv1 in 0 1\n.end\n";
        Net net = load(write_deck(folder, name, {{"main.sp", main}, {"blk.dspf", dspf}}));
        const Parasitics p = par_of(net, "xi", "a");
        EXPECT_EQ(std::make_tuple(p.r_count, p.c_count), std::make_tuple(1u, 1u)) << name;
        EXPECT_TRUE(has_code(net, "dspf_device_in_block")) << name;
    }
}

const char* const kGroundDeck = R"(* t
.subckt buf in vss
r9 in vss 1k
.ends
.include 'hgnd.dspf'
x0 a 0 top
va a 0 1
.end
)";

const char* const kGroundDspf = R"(*|DSPF 1.0
*|DIVIDER /
*|DELIMITER :
.SUBCKT top A gnd
*|NET A 1e-15
*|P (A I 0 0 0)
*|I (X1:IN X1 IN I 0 0 0)
R1 A X1:IN 10
*|NET gnd 2e-15
*|P (gnd B 0 0 0)
*|I (X1:VSS X1 VSS B 0 0 0)
R2 gnd X1:VSS 0.5
* Instance Section
X1 X1:IN X1:VSS buf
.ENDS
)";

const char* const kGroundFlat = R"(*|DSPF 1.0
*|DIVIDER /
*|DELIMITER :
*|NET in 1e-15
*|P (in I 0 0 0)
*|I (M1:G M1 G I 1e-16 0 0)
R1 in M1:G 10
C1 M1:G gnd:1 1e-16
*|NET gnd 5e-15
*|P (gnd B 0 0 0)
*|I (M1:S M1 S B 0 0 0)
*|S (gnd:1 0 0)
R2 gnd gnd:1 1
R3 gnd:1 M1:S 2
*|NET out 1e-15
*|I (M1:D M1 D B 0 0 0)
R4 M1:D out 3
* Instance Section
M1 M1:D M1:G M1:S M1:S nch W=1u L=0.1u
.model nch nmos level=1
vin in 0 1
rl out vdd 1k
vdd vdd 0 1
.end
)";

TEST(QueryDspf, GroundBlock) {
    // a hierarchical DSPF with a block named `gnd` (review: a trace up from
    // it panicked, and `gnd` and its sub-nodes gave other pins)
    TempFolder folder;
    Net net = load(
        write_deck(folder, "ground_block", {{"hgnd.sp", kGroundDeck}, {"hgnd.dspf", kGroundDspf}}));
    const NetTrace up = net.trace_net("x0.x1", "vss", TraceDir::Up, 3, all_page()).get();
    Pairs hops;
    for (const Hop& h : up.hops.items)
        hops.emplace_back(h.to_scope, h.to_net);
    // (the port `gnd` of `top` is the net of the X line: `nr_port_gnd`)
    EXPECT_EQ(hops, (Pairs{{"x0", "0"}, {"", "0"}}));
    const NetInfo a = logical(net, "x0", "gnd");
    const NetInfo b = logical(net, "x0", "X1:VSS");
    EXPECT_TRUE(a.is_port && b.is_port);
    EXPECT_FALSE(a.is_ground || b.is_ground);
    EXPECT_EQ(pins(a), pins(b));
    EXPECT_EQ(pins(a), (Pairs{{"x1", "vss"}}));
    // a flat DSPF as the deck: the block and its sub-node are one net
    net = load(write_deck(folder, "ground_flat", {{"flat.sp", kGroundFlat}}));
    const NetInfo g = logical(net, "", "gnd");
    EXPECT_EQ(pins(g), pins(logical(net, "", "gnd:1")));
    EXPECT_EQ(g.total, 4u) << ::testing::PrintToString(pins(g));
}

const char* const kAmpDspf = R"(*|DSPF 1.0
*|DIVIDER /
*|DELIMITER :
.SUBCKT amp IN OUT VDD VSS
*|NET IN 1e-15
*|P (IN I 0 0 0)
*|I (M1:G M1 G I 1e-16 0 0)
R1 IN M1:G 10
C1 M1:G VSS 1e-16
*|NET OUT 2e-15
*|P (OUT O 0 0 0)
*|I (M1:D M1 D B 0 0 0)
R2 M1:D OUT 20
C2 OUT VSS 5e-16
*
* Instance Section
*
CMIM0 OUT VSS 1p
RPOLY0 VDD M1:D 10k
M1 M1:D M1:G VSS VSS nch W=1u L=0.1u
.ENDS
)";

const char* const kAmpDeck = R"(* t
.include 'inst_rc.dspf'
.model nch nmos level=1
xa in out vdd 0 amp
vdd vdd 0 1
vin in 0 0.5
.end
)";

TEST(QueryDspf, InstanceSectionDevices) {
    // R and C devices at the start of the instance section are devices, and
    // do not join `VDD` and `OUT`
    const string text = kAmpDspf;
    TempFolder folder;
    for (const auto& [name, dspf] : std::vector<std::pair<string, string>>{
             {"marked", text}, {"unmarked", replaced(text, "* Instance Section\n", "")}}) {
        Net net =
            load(write_deck(folder, name, {{"inst_rc.sp", kAmpDeck}, {"inst_rc.dspf", dspf}}));
        const Summary s = net.summary();
        EXPECT_TRUE(s.has_expanded) << name;
        EXPECT_EQ(total_of(s.expanded_devices, "resistor"), 1u) << name;
        EXPECT_EQ(total_of(s.expanded_devices, "mosfet"), 1u) << name;
        const NetInfo vdd = logical(net, "xa", "vdd");
        EXPECT_EQ(lower(vdd.net), "vdd") << name;
        EXPECT_EQ(pins(vdd), (Pairs{{"rpoly0", "1"}})) << name;
        const Parasitics p = par_of(net, "xa", "out");
        EXPECT_EQ(p.r_count, 1u) << name;
        EXPECT_EQ(opt(p.has_r_sum, p.r_sum), 20.0) << name;
        // without the marker line, `CMIM0` (it touches `OUT`) is read as a
        // parasitic of `OUT`, and `RPOLY0` (it touches `VDD`) as a device
        EXPECT_EQ(has_code(net, "dspf_device_in_block"), name == "unmarked") << name;
    }
}

TEST(QueryDspf, UnreadValues) {
    TempFolder folder;
    Net net = load(write_deck(
        folder, "unread",
        {{"main.sp", "* t\n.param rpar=3\n.include 'blk.dspf'\nxi in out blk\nv1 in 0 1\n.end\n"},
         {"blk.dspf", "*|DSPF 1.0\n.SUBCKT blk A B\n*|NET A 1e-15\n*|P (A I 0 0 0)\nR1 A A:1 "
                      "10\nR2 A:1 A:2\n+ 5\nR3 A:2 A:3 rpar\nC5 A:5 B 1e-16\nR6 A:3 A:4 "
                      "2*rpar\nR4 A:3 B 1\nC7 A:1 zz 1f\n.ENDS\n"}}));
    const Parasitics p = par_of(net, "xi", "a");
    EXPECT_EQ(p.r_count, 4u);
    EXPECT_FALSE(p.has_r_sum);
    EXPECT_EQ(p.c_count, 2u);
    ASSERT_FALSE(p.caveats.empty());
    EXPECT_TRUE(contains(p.caveats[0], "3 parasitic values")) << joined(p.caveats);
    // a node only on a capacitor (`A:5`, `<net>:` name) is a node of `A`
    EXPECT_EQ(lower(logical(net, "xi", "A:5").net), "a");
    // a node that only a parasitic C touches: no pin, and a caveat
    const NetInfo z = logical(net, "xi", "zz");
    EXPECT_EQ(z.total, 0u);
    EXPECT_TRUE(any_holds(z.caveats, "only parasitic")) << joined(z.caveats);
    EXPECT_EQ(info(net, "xi", "zz", NetView::Physical).total, 1u);
}

TEST(QueryDspf, HierBlocksBelowTheScope) {
    Net net = load(hier_path("pre.sp"));
    // `*|NET XB0/mid`: net `mid` of `xb0` below the scope `top`
    const Parasitics mid = par_of(net, "xtop.xb0", "mid");
    EXPECT_EQ(std::make_tuple(mid.r_count, mid.c_count, mid.pins), std::make_tuple(4u, 1u, 4u));
    EXPECT_TRUE(mid.has_r_sum && close_rel(mid.r_sum, 50.0, 1e-9));
    EXPECT_EQ(located(mid), at("XB0/mid", "xtop"));
    ASSERT_FALSE(mid.caveats.empty());
    EXPECT_TRUE(contains(mid.caveats[0], "a path below `xtop`")) << joined(mid.caveats);
    const Parasitics mid1 = par_of(net, "xtop.xb1", "MID");
    EXPECT_EQ(located(mid1), at("XB1/mid", "xtop"));
    EXPECT_EQ(mid1.r_count, 2u);
    // the nets of the scope itself, as before: no location
    EXPECT_EQ(located(par_of(net, "xtop", "n1")), kHere);
    const DspfFile f = first_dspf(net);
    EXPECT_EQ(std::make_tuple(f.nets, f.unmatched_nets, f.nets_below), std::make_tuple(5u, 0u, 2u));
    ASSERT_TRUE(f.has_instance_pins);
    EXPECT_EQ(std::make_tuple(f.instance_pins.records, f.instance_pins.resolved),
              std::make_tuple(11u, 11u));
    EXPECT_TRUE(codes(net).empty()) << shown(all_diags(net));
    // the JSON of a flat file that fits has neither field
    const Json flat = json(load(repo("golden/cases/dspf_backannot/deck.sp")).summary());
    for (const Json& file : flat["dspf"].elements()) {
        EXPECT_FALSE(file.has("nets_below"));
        EXPECT_FALSE(file.has("instance_pins"));
    }
}

TEST(QueryDspf, HierNetNamedFromAbove) {
    Net net = load(hier_path("pre.sp"));
    // `A` of `xb0` and `A` of `xb0.xi0` are the net `IN` of `top`
    for (const char* scope : {"xtop.xb0", "xtop.xb0.xi0"}) {
        const Parasitics p = par_of(net, scope, "a");
        EXPECT_EQ(located(p), at("IN", "xtop")) << scope;
        EXPECT_EQ(p.r_count, 3u);
        ASSERT_FALSE(p.caveats.empty());
        EXPECT_TRUE(contains(p.caveats[0], "top-most name")) << joined(p.caveats);
    }
    // `Y` of `xb0.xi0` is `mid` of `xb0`; `Y` of `xb1.xi1` is `OUT`
    EXPECT_EQ(located(par_of(net, "xtop.xb0.xi0", "y")), at("XB0/mid", "xtop"));
    EXPECT_EQ(located(par_of(net, "xtop.xb1.xi1", "Y")), at("OUT", "xtop"));
    // `A` of `xb1.xi1` is `mid` of `xb1`
    EXPECT_EQ(located(par_of(net, "xtop.xb1.xi1", "a")), at("XB1/mid", "xtop"));
    // a net with no block, at any level, and the levels above the scope
    EXPECT_FALSE(par(net, "xtop.xb0.xi0", "vdd"));
    EXPECT_FALSE(par(net, "xtop", "vdd"));
    EXPECT_FALSE(par(net, "", "in"));
    // the physical view too
    const NetInfo p = info(net, "xtop.xb0", "mid", NetView::Physical);
    EXPECT_TRUE(p.has_parasitics && p.parasitics.from_other_level);
    EXPECT_EQ(p.parasitics.dspf_net, "XB0/mid");
}

// The scope of `.option sim_dspf` is an instance first: as written, or with
// the `X` of its name left out. HSPICE reads the scope `top` as the instance
// `xtop` when there is one (kit `hier_scope_twice`: `Nets parsed 2`, 5 new
// nets with `xtop` and `xtop2`, where the subckt scope `inv` of
// `flat_scope_def` expands each of its 4 instances), and as the subckt `top`
// when there is none.
TEST(QueryDspf, HierScopeInstanceAndDefinitionUsedTwice) {
    // kit `hier_scope_twice`: `top` used twice (`xtop`, `xtop2`)
    Net net = kit_deck("hier_scope_twice");
    EXPECT_TRUE(par(net, "xtop.xb0", "mid"));
    EXPECT_FALSE(par(net, "xtop2.xb0", "mid"));
    const DspfFile f = first_dspf(net);
    EXPECT_EQ(f.scope, "top");
    EXPECT_EQ(f.subckt, "top");
    // kits `hier_scope_twice_ac` and `hier_scope_twice_ac_rev`: a 1 Mohm
    // block gives vm(out) = 9.9701e-04 for `xtop` and 0.3333 (no block) for
    // `xtop2`, whichever `X` line comes first
    for (const char* deck : {"hier_scope_twice_ac", "hier_scope_twice_ac_rev"}) {
        net = kit_deck(deck);
        const Parasitics p = par_of(net, "xtop.xb0", "mid");
        EXPECT_TRUE(p.has_r_sum && close_rel(p.r_sum, 1e6 + 1.0, 1e-9)) << deck;
        EXPECT_FALSE(par(net, "xtop2.xb0", "mid")) << deck;
    }
    // kit `hier_scope_x_dropped`: `xa` and `xtop`: `xtop` only
    net = kit_deck("hier_scope_x_dropped");
    EXPECT_TRUE(par(net, "xtop.xb0", "mid"));
    EXPECT_FALSE(par(net, "xa.xb0", "mid"));
    // kit `hier_scope_twice_names`: `xa` and `xb`, no `xtop`: the subckt
    // `top`, so both instances (vm(out) and vm(out2) = 9.9701e-04)
    net = kit_deck("hier_scope_twice_names");
    for (const char* scope : {"xa.xb0", "xb.xb0"})
        EXPECT_TRUE(par(net, scope, "mid")) << scope;
    // the same in the hierarchy of `pre.sp`, and through the ports
    TempFolder folder;
    net = hier_pre(
        folder, "hier_twice",
        [](string t) {
            return replaced(t, "xtop in out vdd 0 top\n",
                            "xa in out vdd 0 top\nxb in out2 vdd 0 top\n");
        },
        same);
    for (const auto& [scope, top] :
         std::vector<std::pair<string, string>>{{"xa.xb0", "xa"}, {"xb.xb0", "xb"}}) {
        EXPECT_EQ(located(par_of(net, scope, "mid")).second, top) << scope;
    }
    EXPECT_TRUE(par(net, "xb.xb1.xi0", "a"));
    // the scope is one instance as written: that one only
    net = hier_pre(
        folder, "hier_instance",
        [](string t) {
            return replaced(replaced(t, "xtop in out vdd 0 top\n",
                                     "xtop in out vdd 0 top\nxtop2 in out2 vdd 0 top\n"),
                            "sim_dspf=\"top top.dspf\"", "sim_dspf=\"xtop top.dspf\"");
        },
        same);
    EXPECT_TRUE(par(net, "xtop.xb0", "mid"));
    EXPECT_TRUE(par(net, "xtop.xb0.xi0", "a"));
    EXPECT_FALSE(par(net, "xtop2.xb0", "mid"));
    EXPECT_FALSE(par(net, "xtop2.xb0.xi0", "a"));
    EXPECT_EQ(first_dspf(net).nets_below, 2u);
}

TEST(QueryDspf, HierSubcktInsideAndOutsideTheScope) {
    // `buf` is also used at the top level, outside the scope `top` (the
    // instance `xtop`)
    TempFolder folder;
    Net net = hier_pre(
        folder, "hier_outside",
        [](string t) {
            return replaced(t, "xtop in out vdd 0 top\n",
                            "xtop in out vdd 0 top\nxbuf in o3 vdd 0 buf\n");
        },
        same);
    EXPECT_TRUE(par(net, "xtop.xb0", "mid"));
    EXPECT_FALSE(par(net, "xbuf", "mid"));
    EXPECT_FALSE(par(net, "xbuf.xi0", "a"));
    const SubcktInfo buf = net.subckt_info("buf", all_page()).get();
    EXPECT_FALSE(buf.has_parasitics);
    const auto c = std::find_if(buf.caveats.begin(), buf.caveats.end(),
                                [](const string& x) { return contains(x, "sim_dspf"); });
    ASSERT_NE(c, buf.caveats.end()) << "caveat";
    EXPECT_TRUE(contains(*c, "names 2 instances of `buf` below the instance `xtop` (`xb0`, "
                             "`xb1`), and 2 `*|NET` blocks"))
        << *c;
    EXPECT_TRUE(contains(*c, "an instance of `buf` elsewhere has none")) << *c;
    const SubcktInfo inv = net.subckt_info("inv", all_page()).get();
    EXPECT_TRUE(any_holds(inv.caveats, "names 4 instances of `inv`")) << joined(inv.caveats);
    // the scope itself has no such caveat
    const SubcktInfo top = net.subckt_info("top", all_page()).get();
    EXPECT_TRUE(top.caveats.empty()) << joined(top.caveats);
}

TEST(QueryDspf, HierLiteralNameFirst) {
    // a net of `top` written `XB0/mid` in the pre-layout netlist: the block
    // is that net, as before
    TempFolder folder;
    Net net = hier_pre(
        folder, "hier_literal",
        [](string t) {
            return replaced(t, "XB1 n1 OUT VDD VSS buf\n",
                            "XB1 n1 OUT VDD VSS buf\nR9 XB0/mid 0 1k\n");
        },
        same);
    EXPECT_EQ(located(par_of(net, "xtop", "xb0/mid")), kHere);
    EXPECT_FALSE(par(net, "xtop.xb0", "mid"));
    EXPECT_EQ(first_dspf(net).nets_below, 1u);
}

TEST(QueryDspf, HierNamesThatDoNotFit) {
    TempFolder folder;
    Net net = hier_pre(folder, "hier_misses", same, [](string t) {
        return replaced(t, "*|NET OUT 8e-16\n",
                        "*|NET XB9/mid 1e-15\nR20 XB9/mid XB9/mid:1 1\n"
                        "*|NET XB0/nosuch 1e-15\nR21 XB0/nosuch XB0/nosuch:1 1\n"
                        "*|NET XB0/XI0/MN1/z 1e-15\nR22 XB0/XI0/MN1/z XB0/XI0/MN1/z:1 1\n"
                        "*|NET floating 1e-15\nR23 floating floating:1 1\n"
                        "*|NET OUT 8e-16\n"
                        "*|I (XB0/XI0/MN9:G XB0/XI0/MN9 G I 0 0 0)\n"
                        "*|I (XB0/XI0/MN1:Q XB0/XI0/MN1 Q I 0 0 0)\n"
                        "*|I (XB0/XQ/MN1:G XB0/XQ/MN1 G I 0 0 0)\n"
                        "*|I (XB0/XI1:A XB0/XI1 A I 0 0 0)\n"
                        "*|I (XB0/XI1:Z XB0/XI1 Z I 0 0 0)\n");
    });
    EXPECT_EQ(codes(net), (std::vector<string>{"dspf_net_unmatched", "dspf_path_instance_missing",
                                               "dspf_path_net_missing", "dspf_device_missing",
                                               "dspf_pin_unknown"}));
    // the existing diagnostic: a name with no divider
    EXPECT_EQ(diag_text(net, "dspf_net_unmatched"),
              "1 of the 9 `*|NET` blocks of `top.dspf` name no net of `top` (`floating`): they "
              "give no parasitics (HSPICE: \"no match for net\")");
    EXPECT_EQ(diag_text(net, "dspf_path_instance_missing"),
              "2 `*|NET` blocks and 1 `*|I` record of `top.dspf` name a path through an instance "
              "that `top` does not have below it: `XB9/mid` (no `XB9` in `top`), "
              "`XB0/XI0/MN1/z` (`MN1` in `inv` at `xb0.xi0` is a mosfet, not an instance), "
              "`XB0/XQ/MN1` of `*|NET OUT` (no `XQ` in `buf` at `xb0`): the blocks give no "
              "parasitics, and HSPICE does not expand the `*|NET` block that holds such a "
              "record (HSPICE: \"netlist missing instance\"): its net gets none of the R and C "
              "of the block, only the total capacitance of its `*|NET` line as one capacitor");
    EXPECT_EQ(diag_text(net, "dspf_path_net_missing"),
              "1 `*|NET` block of `top.dspf` names a net that the instance at the end of the "
              "path does not have: `XB0/nosuch` (no net `nosuch` in `buf` at `xb0`): they give "
              "no parasitics");
    EXPECT_TRUE(contains(diag_text(net, "dspf_device_missing"),
                         "`XB0/XI0/MN9` of `*|NET OUT` (no `MN9` in `inv` at `xb0.xi0`)"));
    const string pin = diag_text(net, "dspf_pin_unknown");
    EXPECT_TRUE(starts_with(pin, "2 `*|I` records")) << pin;
    EXPECT_TRUE(contains(pin, "`XB0/XI0/MN1:Q` (a mosfet with 4 pins; default terminal names D, "
                              "G, S, B)"))
        << pin;
    EXPECT_TRUE(contains(pin, "`XB0/XI1:Z` (subckt `inv` has no port `Z`)")) << pin;
    const DspfFile f = first_dspf(net);
    EXPECT_EQ(std::make_tuple(f.nets, f.unmatched_nets, f.nets_below), std::make_tuple(9u, 4u, 2u));
    // 11 + 5 records: the port `A` of `XB0/XI1` fits
    ASSERT_TRUE(f.has_instance_pins);
    EXPECT_EQ(std::make_tuple(f.instance_pins.records, f.instance_pins.resolved),
              std::make_tuple(16u, 12u));
    // the blocks that fit still give parasitics
    EXPECT_TRUE(par(net, "xtop.xb0", "mid"));
    // `OUT` holds the records of a missing instance and device: HSPICE does
    // not expand it (a pin that names no terminal does not stop it)
    const Parasitics out = par_of(net, "xtop", "out");
    EXPECT_EQ(std::make_tuple(out.r_count, out.c_count), std::make_tuple(0u, 1u));
    EXPECT_TRUE(out.has_c_sum && close_rel(out.c_sum, 8e-16, 1e-9));
    EXPECT_EQ(f.nets_not_expanded, 1u);
}

// A name of the file can hold a `.`, the divider of an instance path: it is
// one name, also where its first part names an instance.
TEST(QueryDspf, HierNameWithADotThatDoesNotFit) {
    TempFolder folder;
    Net net = hier_pre(folder, "hier_dotted_miss", same, [](string t) {
        return replaced(t, "*|NET OUT 8e-16\n",
                        "*|NET XB0.XI9/z 1e-15\nR20 XB0.XI9/z XB0.XI9/z:1 1\n"
                        "*|NET XB0.XI0/nosuch 1e-15\nR21 XB0.XI0/nosuch XB0.XI0/nosuch:1 1\n"
                        "*|NET OUT 8e-16\n"
                        "*|I (XB0/XI0.XQ/MN1:G XB0/XI0.XQ/MN1 G I 0 0 0)\n");
    });
    const string missing = diag_text(net, "dspf_path_instance_missing");
    EXPECT_TRUE(contains(missing, "`XB0.XI9/z` (no `XB0.XI9` in `top`), `XB0/XI0.XQ/MN1` of "
                                  "`*|NET OUT` (no `XI0.XQ` in `buf` at `xb0`)"))
        << missing;
    // the names joined by `.` are an instance path
    EXPECT_TRUE(contains(diag_text(net, "dspf_path_net_missing"),
                         "`XB0.XI0/nosuch` (no net `nosuch` in `inv` at `xb0.xi0`)"));
}

// A path through an `X` line that makes no instance, here for its node count
TEST(QueryDspf, HierLineThatMakesNoInstance) {
    TempFolder folder;
    Net net = load(write_deck(folder, "node_count",
                              {{"main.sp", "* t\n.option sim_dspf='t.spf'\n.subckt leaf a b\n"
                                           "r1 a b 1\n.ends\n.subckt top p\nx1 p leaf\n.ends\n"
                                           "xt n top\n.end\n"},
                               {"t.spf", "*|DSPF 1.5\n*|NET xt/x1/z 1p\n"
                                         "R1 xt/x1/z xt/x1/z:1 1\n"}}));
    EXPECT_TRUE(contains(diag_text(net, "dspf_path_instance_missing"),
                         "(`x1` in `top` at `xt` calls subckt `leaf` and makes no instance)"))
        << diag_text(net, "dspf_path_instance_missing");
}

// A `*|I` record whose path names an element that is not there stops the
// expansion of its whole block. HSPICE lists the net under "were not
// expanded" (`netlist missing instance "TOP/XB0/XI9/MN1"`), counts `error
// net 1`, and writes the R of `n1` only (2 of 5).
TEST(QueryDspf, HierMissingInstanceIsNotExpanded) {
    // kit `hier_missing_instance`: `XB0/XI9/MN1` in `*|NET XB0/mid`
    Net net = kit_deck("hier_missing_instance");
    const Parasitics mid = par_of(net, "xtop.xb0", "mid");
    expect_not_expanded(mid, "XB0/mid", 2e-15);
    EXPECT_EQ(located(mid), at("XB0/mid", "xtop"));
    // a net below that the ports join to it: `Y` of `xb0.xi0`
    expect_not_expanded(par_of(net, "xtop.xb0.xi0", "y"), "XB0/mid", 2e-15);
    // the control net is expanded
    const Parasitics n1 = par_of(net, "xtop", "n1");
    EXPECT_EQ(std::make_tuple(n1.r_count, n1.c_count, n1.caveats.size()),
              std::make_tuple(2u, 1u, std::size_t{0}));
    const DspfFile f = first_dspf(net);
    EXPECT_EQ(std::make_tuple(f.nets, f.unmatched_nets, f.nets_below, f.nets_not_expanded),
              std::make_tuple(2u, 0u, 1u, 1u));
    EXPECT_EQ(codes(net), std::vector<string>{"dspf_path_instance_missing"});
    string d = diag_text(net, "dspf_path_instance_missing");
    EXPECT_TRUE(starts_with(d, "1 `*|I` record of `top.dspf` names a path through an instance "
                               "that `top` does not have below it: `XB0/XI9/MN1` of `*|NET "
                               "XB0/mid` (no `XI9` in `buf` at `xb0`): HSPICE does not expand "
                               "the `*|NET` block that holds such a record (HSPICE: \"netlist "
                               "missing instance\")"))
        << d;
    // kit `hier_missing_device`: a device that is not there (`XB0/XI0/MN9`)
    net = kit_deck("hier_missing_device");
    expect_not_expanded(par_of(net, "xtop.xb0", "mid"), "XB0/mid", 2e-15);
    EXPECT_EQ(codes(net), std::vector<string>{"dspf_device_missing"});
    d = diag_text(net, "dspf_device_missing");
    EXPECT_TRUE(contains(d, "`XB0/XI0/MN9` of `*|NET XB0/mid` (no `MN9` in `inv` at `xb0.xi0`): "
                            "HSPICE does not expand"))
        << d;
    // kit `flat_missing_device`: flat names, the scope the subckt `inv` (4
    // instances, each listed as not expanded): `MN9` in `*|NET ai`
    net = kit_deck("flat_missing_device");
    for (const string& inv : kInvs) {
        expect_not_expanded(par_of(net, inv, "ai"), "ai", 2e-15);
        EXPECT_EQ(par_of(net, inv, "y").r_count, 2u) << inv;
    }
    EXPECT_EQ(first_dspf(net).nets_not_expanded, 1u);
    EXPECT_TRUE(
        contains(diag_text(net, "dspf_device_missing"), "`MN9` of `*|NET ai` (no `MN9` in `inv`)"));
    // kit `hier_lumpcap_ac`: the capacitor is the total of the `*|NET` line
    // (1n), not the sum of the C of the block (3 x 1p): the `.ac` gives
    // vm(out) = 1.5892e-05 at 10 kHz, as a 1n on `mid` does
    net = kit_deck("hier_lumpcap_ac");
    expect_not_expanded(par_of(net, "xtop.xb0", "mid"), "XB0/mid", 1e-9);
}

TEST(QueryDspf, HierHeaderCharacters) {
    // `*|DIVIDER .` and `*|DELIMITER #`, per file
    TempFolder folder;
    Net net = hier_pre(folder, "hier_header", same, [](string t) {
        return replaced(replaced(replaced(t, "/", "."), ":", "#"), "C5 OUT VSS 5e-16\n",
                        "C5 OUT VSS 5e-16\nC6 OUT#7 VSS 1e-16\n");
    });
    const Parasitics mid = par_of(net, "xtop.xb0", "mid");
    EXPECT_EQ(located(mid), at("XB0.mid", "xtop"));
    ASSERT_FALSE(mid.caveats.empty());
    EXPECT_TRUE(contains(mid.caveats[0], "the divider is `.`")) << joined(mid.caveats);
    // `OUT#7` is a node of `OUT` by the delimiter `#`
    EXPECT_EQ(par_of(net, "xtop", "out").c_count, 2u);
    DspfFile f = first_dspf(net);
    EXPECT_EQ(std::make_tuple(f.unmatched_nets, f.nets_below), std::make_tuple(0u, 2u));
    EXPECT_TRUE(f.has_instance_pins);
    EXPECT_EQ(f.instance_pins.resolved, 11u);
    EXPECT_TRUE(codes(net).empty()) << shown(all_diags(net));
    // a `*|I` record with its first field only: split at the delimiter
    net = hier_pre(folder, "hier_delimiter_split", same, [](string t) {
        return replaced(replaced(t, "*|DELIMITER :", "*|DELIMITER #"),
                        "*|I (XB1/XI1/MN1:D XB1/XI1/MN1 D B 0 0 0)", "*|I (XB1/XI1/MN1#D)");
    });
    f = first_dspf(net);
    EXPECT_TRUE(f.has_instance_pins);
    EXPECT_EQ(std::make_tuple(f.instance_pins.records, f.instance_pins.resolved),
              std::make_tuple(11u, 11u));
}

TEST(QueryDspf, HierLetterCase) {
    TempFolder folder;
    Net net = hier_pre(
        folder, "hier_case", [](string t) { return replaced(t, "XB0 IN n1", "xB0 IN n1"); },
        [](string t) {
            return replaced(replaced(t, "XB0/mid", "Xb0/MiD"), "XB0/XI0/MN1", "xb0/Xi0/mN1");
        });
    EXPECT_EQ(located(par_of(net, "XTOP.XB0", "Mid")), at("Xb0/MiD", "xtop"));
    const DspfFile f = first_dspf(net);
    EXPECT_EQ(std::make_tuple(f.unmatched_nets, f.nets_below), std::make_tuple(0u, 2u));
    EXPECT_TRUE(f.has_instance_pins);
    EXPECT_EQ(f.instance_pins.resolved, 11u);
}

// `*|I` records that put the element letter in front of the path, as the
// instance section does: HSPICE does not drop the letter. The kit deck
// `hier_device_letter` (`MXB0/XI0/MN1`, `MXB0/XI0/MP1` in `*|NET XB0/mid`)
// gives `netlist missing instance "TOP/MXB0/XI0/MN1"` (and `MP1`), and the
// net is not expanded (`error net 1`, 2 of 5 R written).
TEST(QueryDspf, HierDeviceLetter) {
    Net net = kit_deck("hier_device_letter");
    expect_not_expanded(par_of(net, "xtop.xb0", "mid"), "XB0/mid", 2e-15);
    const DspfFile f = first_dspf(net);
    EXPECT_TRUE(f.has_instance_pins);
    EXPECT_EQ(std::make_tuple(f.instance_pins.records, f.instance_pins.resolved),
              std::make_tuple(5u, 3u));
    EXPECT_EQ(codes(net), std::vector<string>{"dspf_path_instance_missing"});
    const DiagnosticRow d = diag_of(net, "dspf_path_instance_missing");
    EXPECT_EQ(d.level, "warning");
    EXPECT_TRUE(starts_with(d.message,
                            "2 `*|I` records of `top.dspf` name a path through an instance that "
                            "`top` does not have below it: `MXB0/XI0/MN1` of `*|NET XB0/mid` (no "
                            "`MXB0` in `top`, and HSPICE does not read the path without its "
                            "letter as `XB0/XI0/MN1`)"))
        << d.message;
}

// The decks of the kit that HSPICE expands as netlist-db matches them
// (`expanded 2`, `error net 0`; `golden/NOTES.md`, Findings, DSPF).
TEST(QueryDspf, HierKitDecksThatExpand) {
    for (const auto& [deck, scope, name, block, r] :
         std::vector<std::tuple<string, string, string, string, std::uint64_t>>{
             {"hier_one_level", "xtop.xb0", "mid", "XB0/mid", 3},
             {"hier_two_levels", "xtop.xb0.xi0", "ai", "XB0/XI0/ai", 3},
             {"hier_scope_instance", "xtop.xb0", "mid", "XB0/mid", 3},
             {"hier_divider", "xtop.xb0", "mid", "XB0|mid", 3},
             {"hier_case", "xtop.xb0", "mid", "xb0/MID", 3},
             {"hier_net_from_above", "xtop.xb0.xi0", "a", "IN", 2},
         }) {
        Net net = kit_deck(deck);
        const Parasitics p = par_of(net, scope, name);
        EXPECT_EQ(located(p).first, block) << deck;
        EXPECT_EQ(p.r_count, r) << deck;
        EXPECT_EQ(par_of(net, "xtop", "n1").r_count, 2u) << deck;
        EXPECT_TRUE(codes(net).empty()) << deck << ": " << shown(all_diags(net));
        EXPECT_EQ(first_dspf(net).nets_not_expanded, 0u) << deck;
    }
    // kit `flat_scope_def`: the subckt scope `inv`, each of its 4 instances
    Net net = kit_deck("flat_scope_def");
    for (const string& inv : kInvs) {
        EXPECT_EQ(par_of(net, inv, "ai").r_count, 3u) << inv;
        EXPECT_EQ(par_of(net, inv, "y").r_count, 2u) << inv;
    }
    EXPECT_TRUE(codes(net).empty()) << shown(all_diags(net));
}

// A `*|I` record whose pin names no terminal of its element does not stop
// the expansion: the kit deck `hier_pin_unknown` (`XB0/XI1/RA:Q` in `*|NET
// XB0/mid`) gives `error net 0`, 5 R written, and no message.
TEST(QueryDspf, HierPinUnknownIsExpanded) {
    Net net = kit_deck("hier_pin_unknown");
    const Parasitics mid = par_of(net, "xtop.xb0", "mid");
    EXPECT_EQ(std::make_tuple(mid.r_count, mid.c_count, mid.pins), std::make_tuple(3u, 1u, 4u));
    EXPECT_EQ(first_dspf(net).nets_not_expanded, 0u);
    EXPECT_EQ(codes(net), std::vector<string>{"dspf_pin_unknown"});
    const string d = diag_text(net, "dspf_pin_unknown");
    EXPECT_TRUE(contains(d, "`XB0/XI1/RA:Q` (a resistor with 2 pins")) << d;
    EXPECT_TRUE(ends_with(d, ": the pins are not matched. HSPICE expands the net all the same, "
                             "with no message"))
        << d;
}

TEST(QueryDspf, FlatAnswersHierarchicalElementPaths) {
    Net net = load(hier_path("post.sp"));
    // the literal name answers as before
    const ElementInfo lit = net.element_info("xtop.mxb0/xi0/mn1").get();
    EXPECT_TRUE(lit.caveats.empty()) << joined(lit.caveats);
    // the path of the hierarchy the names came from: the device-letter form
    for (const char* asked : {"xtop.xb0.xi0.mn1", "XTOP.Xb0.XI0.mN1"}) {
        const ElementInfo e = net.element_info(asked).get();
        EXPECT_EQ(e.path, "xtop.mxb0/xi0/mn1") << asked;
        EXPECT_EQ(e.kind, "mosfet");
        EXPECT_EQ(pin_rows(e.pins), pin_rows(lit.pins));
        ASSERT_FALSE(e.caveats.empty());
        EXPECT_TRUE(starts_with(e.caveats[0], "`" + lower(asked) +
                                                  "` names no element as written: it is read as "
                                                  "`xtop.mxb0/xi0/mn1`, because the DSPF `"))
            << joined(e.caveats);
        EXPECT_TRUE(contains(e.caveats[0], "included as the netlist of `top`, flattens the levels "
                                           "below `xtop` into names joined by `/`"))
            << joined(e.caveats);
    }
    EXPECT_EQ(net.resolve_element("xtop.xb1.xi1.mp1").get().path, "xtop.mxb1/xi1/mp1");
    EXPECT_EQ(net.resolve_model("xtop.xb1.xi1.mp1", {}, all_page()).get().path,
              "xtop.mxb1/xi1/mp1");
    // a path that names nothing either way: the error as before
    const string err = net.element_info("xtop.xb0.xi9.mn1").err().message;
    EXPECT_TRUE(contains(err, "no element named `xtop.xb0.xi9.mn1`")) << err;
}

TEST(QueryDspf, FlatAnswersHierarchicalScopes) {
    Net net = load(hier_path("post.sp"));
    const NetInfo mid = logical(net, "xtop.xb0", "mid");
    EXPECT_EQ(mid.scope, "xtop");
    EXPECT_EQ(mid.net, "XB0/mid");
    const NetInfo lit = logical(net, "xtop", "XB0/mid");
    EXPECT_EQ(pins(mid), pins(lit));
    EXPECT_EQ(mid.has_parasitics, lit.has_parasitics);
    EXPECT_EQ(fields(mid.parasitics), fields(lit.parasitics));
    ASSERT_FALSE(mid.caveats.empty());
    EXPECT_TRUE(starts_with(mid.caveats[0], "`xtop.xb0` is no instance: the DSPF `"))
        << joined(mid.caveats);
    EXPECT_TRUE(contains(mid.caveats[0], "names that start with `xb0/`"));
    // a pin node of a level below: the net of its block
    EXPECT_EQ(logical(net, "xtop.xb0.xi0", "MN1:G").net, "IN");
    // a full node name below the scope
    EXPECT_EQ(logical(net, "xtop", "xb0.mid").net, "XB0/mid");
    // a trace starts there
    EXPECT_EQ(net.trace_net("xtop.xb0", "mid", TraceDir::Up, 2, all_page()).get().scope, "xtop");
    // a level that is not there, and the parameters of a flattened level
    string err = net.net_info("xtop.nosuch", "mid", NetView::Logical, all_page()).err().message;
    EXPECT_TRUE(contains(err, "no element named `xtop.nosuch`")) << err;
    err = net.resolve_param("xtop.xb0", "w").err().message;
    EXPECT_TRUE(contains(err, "`xtop.xb0` is no instance") &&
                contains(err, "no parameter scope of its own"))
        << err;
    // a net that the level does not have
    err = net.net_info("xtop.xb0", "nosuch", NetView::Logical, all_page()).err().message;
    EXPECT_TRUE(contains(err, "xb0/nosuch")) << err;
}

TEST(QueryDspf, FlatKeptCellAndLiteralFirst) {
    // the instance section keeps `inv` as a cell at `XB0/XI1`, and `top` has
    // a literal instance `XB1` of a cell whose `MN1` is also a flattened
    // device `MXB1/MN1`
    TempFolder folder;
    Net net = hier_post(
        folder, "flat_cell",
        [](string t) {
            return replaced(t, ".include 'top.dspf'\n",
                            ".include 'top.dspf'\n.subckt inv A Y VDD VSS\nMN1 Y A VSS VSS nch "
                            "W=1u L=0.1u\nMP1 Y A VDD VDD pch W=2u L=0.1u\n.ends\n.subckt one "
                            "a\nMN1 a a 0 0 nch\n.ends\n");
        },
        [](string t) {
            return replaced(replaced(t,
                                     "MXB0/XI1/MN1 XB0/XI1/MN1:D XB0/XI1/MN1:G VSS VSS nch W=1u "
                                     "L=0.1u\nMXB0/XI1/MP1 XB0/mid XB0/XI1/MP1:G VDD VDD pch W=2u "
                                     "L=0.1u\n",
                                     "XB0/XI1 XB0/XI1/MN1:G XB0/XI1/MN1:D VDD VSS inv\n"),
                            ".ENDS", "XB1 n1 one\nMXB1/MN1 n1 n1 VSS VSS nch\n.ENDS");
        });
    ElementInfo e = net.element_info("xtop.xb0.xi1.mn1").get();
    EXPECT_EQ(e.path, "xtop.xb0/xi1.mn1");
    EXPECT_EQ(e.def, "inv");
    ASSERT_FALSE(e.caveats.empty());
    EXPECT_TRUE(contains(e.caveats[0], "read as `xtop.xb0/xi1.mn1`")) << joined(e.caveats);
    // the cell itself is a scope for nets with either name
    const NetInfo y = logical(net, "xtop.xb0.xi1", "Y");
    EXPECT_EQ(y.scope, "xtop.xb0/xi1");
    EXPECT_EQ(pins(y), pins(logical(net, "xtop.xb0/xi1", "Y")));
    ASSERT_FALSE(y.caveats.empty());
    EXPECT_TRUE(contains(y.caveats[0], "read as `xtop.xb0/xi1`")) << joined(y.caveats);
    // the literal reading first: `XB1` of `top`, then its `MN1`
    e = net.element_info("xtop.xb1.mn1").get();
    EXPECT_EQ(e.path, "xtop.xb1.mn1");
    EXPECT_EQ(e.def, "one");
    EXPECT_TRUE(e.caveats.empty()) << joined(e.caveats);
}

TEST(QueryDspf, FlatOtherDivider) {
    TempFolder folder;
    Net net = hier_post(folder, "flat_pipe", same, [](string t) { return replaced(t, "/", "|"); });
    const ElementInfo e = net.element_info("xtop.xb0.xi0.mn1").get();
    EXPECT_EQ(e.path, "xtop.mxb0|xi0|mn1");
    ASSERT_FALSE(e.caveats.empty());
    EXPECT_TRUE(contains(e.caveats[0], "joined by `|`")) << joined(e.caveats);
    const NetInfo mid = logical(net, "xtop.xb1", "mid");
    EXPECT_EQ(mid.net, "XB1|mid");
    EXPECT_TRUE(mid.has_parasitics);
}

// A DSPF of top-level lines included into two definitions: both hold its
// blocks, as both count its parasitics.
TEST(QueryDspf, IncludedIntoTwoDefinitions) {
    string dspf;
    for (const string& line : lines_of(inv_dspf())) {
        if (!starts_with(line, ".SUBCKT") && !starts_with(line, ".ENDS")) dspf += line + "\n";
    }
    const string main = "* t\n.model nch nmos level=1\n.model pch pmos level=1\n.subckt inv A Y "
                        "VDD VSS\n.include 'f.dspf'\n.ends\n.subckt inv2 A Y VDD VSS\n.include "
                        "'f.dspf'\n.ends\nxi in out vdd 0 inv\nxj out o2 vdd 0 inv2\nvdd vdd 0 "
                        "1\n.end\n";
    TempFolder folder;
    Net net = load(write_deck(folder, "two_defs", {{"main.sp", main}, {"f.dspf", dspf}}));
    for (const auto& [scope, def] :
         std::vector<std::pair<string, string>>{{"xi", "inv"}, {"xj", "inv2"}}) {
        const Parasitics p = par_of(net, scope, "A");
        EXPECT_EQ(std::make_tuple(p.r_count, p.c_count), std::make_tuple(3u, 2u)) << scope;
        const SubcktInfo sub = net.subckt_info(def, all_page()).get();
        EXPECT_TRUE(sub.has_parasitics) << scope;
        EXPECT_EQ(std::make_tuple(sub.parasitics.resistors, sub.parasitics.capacitors),
                  std::make_tuple(5u, 3u))
            << scope;
    }
}

// A definition with two DSPF files has the blocks of both.
TEST(QueryDspf, TwoFilesInOneDefinition) {
    auto dspf = [](const string& net, const string& pin) {
        return "*|DSPF 1.3\n*|DELIMITER :\n*|NET " + net + " 1p\n*|I (xc:" + pin + " xc " + pin +
               " X 0 0 0)\n*|S (" + net + ":1 0 0)\nR9" + net + " xc:" + pin + " " + net +
               ":1 1\nC9" + net + " " + net + ":1 0 1p\n";
    };
    const string main = "* t\n.subckt cell a b\nr1 a b 1k\n.ends\n.subckt top p q\nxc n1 n2 cell\n"
                        "rp p n1:1 1\nrq q n2:1 1\n.include 'a.dspf'\n.include 'b.dspf'\n.ends\n"
                        "x1 in out top\n.end\n";
    TempFolder folder;
    Net net = load(write_deck(
        folder, "two_files",
        {{"main.sp", main}, {"a.dspf", dspf("n1", "a")}, {"b.dspf", dspf("n2", "b")}}));
    const SubcktInfo top = net.subckt_info("top").get();
    EXPECT_EQ(top.parasitics.nets, 2u);
    EXPECT_EQ(top.parasitics.resistors, 2u);
    EXPECT_EQ(top.parasitics.capacitors, 2u);
    // the net of a pin of `cell` below: the block of its net above, in either file
    for (const auto& [port, file] : std::vector<std::pair<string, string>>{
             {"a", "a.dspf"}, {"b", "b.dspf"}}) {
        const NetInfo below = logical(net, "x1.xc", port);
        ASSERT_TRUE(below.has_parasitics) << port;
        EXPECT_TRUE(ends_with(below.parasitics.file, file)) << below.parasitics.file;
    }
}

// A port that is a node of a DSPF net of another name: `net_info` and
// `trace_net` agree that the net is on the port (the trace goes up through
// it, and `is_port` says so).
TEST(QueryDspf, PortOnANetOfAnotherName) {
    const string dspf = "*|DSPF 1.0\n.SUBCKT blk A Y\n*|NET n1 1e-15\n*|P (A I 0 0 0)\nR1 A n1:1 "
                        "10\nR2 n1:1 M1:G 5\n* Instance Section\nM1 Y M1:G 0 0 n\n.ENDS\n";
    const string main =
        "* t\n.model n nmos level=1\n.include 'blk.dspf'\nxi in out blk\nv1 in 0 1\n.end\n";
    TempFolder folder;
    Net net = load(write_deck(folder, "port_other_name", {{"main.sp", main}, {"blk.dspf", dspf}}));
    const NetInfo n1 = logical(net, "xi", "n1");
    const NetTrace up = net.trace_net("xi", "n1", TraceDir::Up, 3, all_page()).get();
    EXPECT_EQ(up.hops.items.size(), 1u);
    EXPECT_TRUE(n1.is_port);
}

// The device-letter form is one rule, the letter of the last name by the
// divider: a path that writes the levels with the file's divider in one name
// reads as the path with dots does.
TEST(QueryDspf, DeviceLetterOfANameWithTheDivider) {
    Net net = load(hier_path("post.sp"));
    for (const char* asked : {"xtop.xb0.xi0.mn1", "xtop.XB0/XI0/MN1"}) {
        EXPECT_EQ(net.element_info(asked).get().path, "xtop.mxb0/xi0/mn1") << asked;
    }
}

// The levels that a DSPF flattens come from the parasitic lines of every
// block of the definition: a first block with no parasitic line does not
// hide those of the later blocks (`XB0/XQ/` here, which no device names).
TEST(QueryDspf, FlatLevelsOfEveryBlock) {
    const string dspf = "*|DSPF 1.5\n*|DIVIDER /\n.SUBCKT top A B\n*|NET A 1e-15\n*|P (A I 0 0 "
                        "0)\n*|NET B 1e-15\n*|P (B I 0 0 0)\nR1 B XB0/XQ/n1 1\nR2 XB0/XQ/n1 "
                        "XB0/XQ/n2 1\nC1 XB0/XQ/n2 0 1f\n.ENDS\n";
    const string main = "* t\n.include 'top.dspf'\nxtop a b top\n.end\n";
    TempFolder folder;
    Net net = load(write_deck(folder, "flat_levels", {{"main.sp", main}, {"top.dspf", dspf}}));
    const NetInfo n2 = logical(net, "xtop.xb0.xq", "n2");
    EXPECT_EQ(n2.scope, "xtop");
    EXPECT_EQ(n2.net, "B");
    ASSERT_FALSE(n2.caveats.empty());
    EXPECT_TRUE(contains(n2.caveats[0], "names that start with `xb0/xq/`")) << joined(n2.caveats);
}

// A block with records only is of the definition that holds its `*|NET` line.
TEST(QueryDspf, ABlockOfRecordsIsOfItsDefinition) {
    const string dspf = "*|DSPF 1.5\n.SUBCKT s1 A B\n*|NET A 1e-13\n*|P (A I 0 0 0)\nR1 A A:1 10\n"
                        ".ENDS\n.SUBCKT s2 C D\n*|NET C 3e-13\n*|P (C I 0 0 0)\n.ENDS\n";
    const string main = "* t\n.include 'two.dspf'\nx1 a b s1\nx2 c d s2\n.end\n";
    TempFolder folder;
    Net net = load(write_deck(folder, "records_only", {{"main.sp", main}, {"two.dspf", dspf}}));
    EXPECT_EQ(par_of(net, "x2", "c").total_cap, 3e-13);
    EXPECT_FALSE(net.net_info("x1", "c", NetView::Logical, all_page()).ok);
}

// A block whose parasitic lines are in no definition (a `.SUBCKT` line that
// the parser skips) goes to the fallback, the top level here, and its
// parasitics are counted there.
TEST(QueryDspf, FallbackBlockIsCounted) {
    const string dspf =
        "*|DSPF 1.5\n.SUBCKT\n*|NET A 1e-15\n*|P (A I 0 0 0)\nR1 A A:1 5\nC1 A:1 0 1f\n.ENDS\n";
    const string main = "* t\n.include 'x.dspf'\nv1 a 0 1\n.end\n";
    TempFolder folder;
    Net net = load(write_deck(folder, "fallback_count", {{"main.sp", main}, {"x.dspf", dspf}}));
    const Summary s = net.summary();
    ASSERT_FALSE(s.dspf.empty());
    EXPECT_EQ(std::make_tuple(s.dspf[0].resistors, s.dspf[0].capacitors), std::make_tuple(1u, 1u));
    EXPECT_EQ(total_of(s.expanded_parasitics, "resistor"), 1u);
    EXPECT_EQ(total_of(s.expanded_parasitics, "capacitor"), 1u);
    EXPECT_EQ(par_of(net, "", "a").r_count, 1u);
}
