// The answers of `element_info`, `instances_of`, `subckt_info` and
// `list_subckts`: their fields, paging, sorting, suggestions and caveats.
#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "query_hier.h"

using namespace query_hier;
using std::string;
using Names = std::vector<string>;

namespace {

Pairs texts_of(const std::vector<NameText>& items) {
    Pairs out;
    for (const NameText& p : items)
        out.emplace_back(p.name, p.text);
    return out;
}

Pairs roles_and_nets(const std::vector<PinNet>& pins) {
    Pairs out;
    for (const PinNet& p : pins)
        out.emplace_back(p.role, p.net);
    return out;
}

// (name, text) of the parameters of an `element_info` answer
Pairs param_texts(const Net& net, const string& path) {
    return texts_of(net.element_info(path).get().params);
}

Page page_of(std::size_t limit, const string& cursor = "") {
    return cursor.empty() ? page_of_size(limit) : page_after(limit, cursor);
}

} // namespace

TEST(HierQueries, ElementInfoPinsAndParams) {
    TempFolder folder;
    Net net = load_text(folder, "einfo",
                        "* t\n"
                        ".model nch nmos level=1\n"
                        ".subckt inv in out vdd vss wn=1u\n"
                        "mn out in vss vss nch w=wn l=0.1u\n"
                        "e1 out 0 in 0 2\n"
                        ".ends\n"
                        "xi a y vdd 0 inv wn=2u\n");
    const ElementInfo m = info(net, "xi.mn");
    EXPECT_EQ(m.kind, "mosfet");
    EXPECT_EQ(m.def, "inv");
    EXPECT_EQ(m.model, "nch");
    EXPECT_EQ(roles_and_nets(m.pins),
              (Pairs{{"d", "out"}, {"g", "in"}, {"s", "vss"}, {"b", "vss"}}));
    EXPECT_EQ(texts_of(m.params), (Pairs{{"w", "wn"}, {"l", "0.1u"}}));
    EXPECT_TRUE(m.caveats.empty()) << joined(m.caveats);
    const ElementInfo x = info(net, "xi");
    Names ports;
    for (const PinNet& p : x.pins)
        ports.push_back(p.role);
    EXPECT_EQ(ports, (Names{"in", "out", "vdd", "vss"}));
    EXPECT_EQ(x.binds_to, "inv");
    // an E line: its nodes and gain as the engine reads them
    const ElementInfo e = info(net, "xi.e1");
    EXPECT_EQ(e.kind, "e");
    EXPECT_TRUE(e.caveats.empty()) << joined(e.caveats);
    EXPECT_EQ(texts_of(e.params), (Pairs{{"gain", "2"}}));
    // these letters count by their letter name
    EXPECT_EQ(expanded(net, "e"), 1u);
    EXPECT_EQ(expanded(net, "mosfet"), 1u);
    EXPECT_EQ(json(m)["pins"][0]["role"].string(), "d");
}

TEST(HierQueries, InstancesOfListsOverrides) {
    TempFolder folder;
    Net net = load_text(folder, "instances",
                        "* t\n"
                        ".param w=1u\n"
                        ".subckt INV a b wn=1u\n"
                        "r1 a b 1\n"
                        ".ends\n"
                        ".subckt buf a b\n"
                        "Xi a b inv WN='w*2'\n"
                        ".ends\n"
                        "X1 a b inv wn=2u M=3\n"
                        "x2 c d Inv\n"
                        "x3 c d buf\n");
    const Paged<InstanceRef> refs = net.instances_of("inv", all_page()).get();
    EXPECT_EQ(refs.total, 3u);
    // `parent | instance | overrides | m`, the names as the lines write them
    Names got;
    for (const InstanceRef& r : refs.items) {
        Names overrides;
        for (const NameText& o : r.overrides)
            overrides.push_back(o.name + "=" + o.text);
        got.push_back(r.parent + " | " + r.instance + " | " + joined(overrides, " ") + " | " +
                      (r.has_m ? r.m : "-"));
    }
    EXPECT_EQ(got, (Names{
                       "(top level) | X1 | wn=2u | 3",
                       "(top level) | x2 |  | -",
                       "buf | Xi | WN=w*2 | -",
                   }));
    ASSERT_FALSE(refs.items.empty());
    EXPECT_EQ(refs.items[0].loc.line, 9u);
    EXPECT_EQ(opt(refs.items[0].has_copies, refs.items[0].copies), 1u);
    // paged
    const Paged<InstanceRef> first = net.instances_of("INV", page_of(2)).get();
    EXPECT_EQ(first.items.size(), 2u);
    EXPECT_EQ(opt(first.has_next, first.next_cursor), "2");
    EXPECT_EQ(row(net, "INV").x_lines, 3u);
    EXPECT_EQ(copies(net, "INV"), 3u);
}

TEST(HierQueries, UnknownNameSuggests) {
    TempFolder folder;
    Net net = load_text(folder, "suggest",
                        "* t\n"
                        ".subckt inv a\n.ends\n"
                        ".subckt nand2 a\n.ends\n"
                        ".subckt p1 a\n.subckt cell a\n.ends\n.ends\n"
                        ".subckt p2 a\n.subckt cell a\n.ends\n.ends\n"
                        "x1 1 inv\n");
    const Reply<SubcktInfo> invv = net.subckt_info("invv");
    ASSERT_TRUE(invv.failed_with(QueryError::Kind::NotFound)) << invv.error.message;
    EXPECT_EQ(invv.error.what, "subckt");
    EXPECT_EQ(invv.error.name, "invv");
    ASSERT_FALSE(invv.error.suggestions.empty());
    EXPECT_EQ(invv.error.suggestions[0], "inv");
    // two nested `cell`: the qualified candidates
    const Reply<Paged<InstanceRef>> cell = net.instances_of("cell", Page());
    ASSERT_TRUE(cell.failed_with(QueryError::Kind::NotFound)) << cell.error.message;
    EXPECT_EQ(cell.error.suggestions, (Names{"p1>cell", "p2>cell"}));
    EXPECT_TRUE(net.subckt_info("p2>cell").ok);
    EXPECT_TRUE(net.subckt_info("INV").ok);
}

TEST(HierQueries, SubcktInfoContents) {
    TempFolder folder;
    Net net = load_text(folder, "sinfo",
                        "* t\n"
                        ".model nch nmos level=1\n"
                        ".model pch pmos level=1\n"
                        ".subckt leaf a b\n"
                        "r1 a b 1\n"
                        ".ends\n"
                        ".subckt top a b vdd wn=1u wp='wn*2'\n"
                        ".param k=3\n"
                        "mn a b 0 0 nch w=wn\n"
                        "mp a b vdd vdd pch w=wp\n"
                        "mn2 a b 0 0 nch w=wn\n"
                        "r1 a b 1k\n"
                        "x1 a b leaf\n"
                        "x2 a b LEAF\n"
                        "x3 a b nosuch\n"
                        ".ends\n"
                        "xt 1 2 3 top\n");
    const SubcktInfo s = net.subckt_info("top", page_of(3)).get();
    EXPECT_EQ(s.name, "top");
    EXPECT_EQ(s.ports, (Names{"a", "b", "vdd"}));
    EXPECT_EQ(texts_of(s.defaults), (Pairs{{"wn", "1u"}, {"wp", "wn*2"}}));
    EXPECT_EQ(texts_of(s.params), (Pairs{{"k", "3"}}));
    std::vector<std::tuple<string, std::size_t, Names>> devs;
    for (const DeviceGroup& d : s.devices_by_type)
        devs.emplace_back(d.type, d.count, d.models);
    EXPECT_EQ(devs, (std::vector<std::tuple<string, std::size_t, Names>>{
                        {"mosfet", 3, {"nch", "pch"}}, {"resistor", 1, {}}}));
    std::vector<std::tuple<string, std::size_t, Names>> kids;
    for (const ChildCall& c : s.children)
        kids.emplace_back(c.subckt, c.x_lines, c.binds_to);
    EXPECT_EQ(kids, (std::vector<std::tuple<string, std::size_t, Names>>{{"leaf", 2, {"leaf"}},
                                                                         {"nosuch", 1, {}}}));
    ASSERT_EQ(s.children.size(), 2u);
    EXPECT_TRUE(s.children[1].unresolved);
    EXPECT_EQ(opt(s.has_copies, s.copies), 1u);
    EXPECT_EQ(s.x_lines, 1u);
    EXPECT_EQ(s.loc.line, 7u);
    // the elements are paged
    EXPECT_EQ(s.elements.total, 7u);
    ASSERT_EQ(s.elements.items.size(), 3u);
    EXPECT_EQ(opt(s.elements.has_next, s.elements.next_cursor), "3");
    EXPECT_EQ(s.elements.items[0].name, "mn");
    EXPECT_EQ(s.elements.items[0].model, "nch");
    EXPECT_EQ(json(s)["devices_by_type"][0]["type"].string(), "mosfet");
    EXPECT_EQ(row(net, "top").devices, 4u);
    EXPECT_EQ(row(net, "top").ports, 3u);
}

TEST(HierQueries, ListSubcktsSortFilterPage) {
    TempFolder folder;
    Net net = load_text(folder, "list",
                        "* t\n"
                        ".subckt Inv a\nr1 a 0 1\n.ends\n"
                        ".subckt nand a\nr1 a 0 1\nr2 a 0 1\nr3 a 0 1\n.ends\n"
                        ".subckt big a\nxi1 a inv\nxi2 a inv\nxn a nand\n.ends\n"
                        ".subckt unused a\nr1 a 0 1\nr2 a 0 1\n.ends\n"
                        "x1 1 big\nx2 1 big\n"
                        ".alter\n"
                        ".subckt late a\n.ends\n"
                        "x9 1 late\n");
    const auto names = [&](SubcktSort sort, const string& filter) {
        return names_of(net.list_subckts(filter, sort, all_page()).get().items);
    };
    // `.alter` definitions are not listed; names in any letter case
    EXPECT_EQ(names(SubcktSort::Name, ""), (Names{"big", "Inv", "nand", "unused"}));
    EXPECT_EQ(names(SubcktSort::Copies, ""), (Names{"Inv", "big", "nand", "unused"}));
    EXPECT_EQ(names(SubcktSort::Devices, ""), (Names{"nand", "unused", "Inv", "big"}));
    // a substring, or a glob with `*` and `?`
    EXPECT_EQ(names(SubcktSort::Name, "N"), (Names{"Inv", "nand", "unused"}));
    EXPECT_EQ(names(SubcktSort::Name, "n*"), Names{"nand"});
    EXPECT_EQ(names(SubcktSort::Name, "?nv"), Names{"Inv"});
    const Paged<SubcktRow> p = net.list_subckts("", SubcktSort::Name, page_of(3)).get();
    EXPECT_EQ(p.total, 4u);
    EXPECT_EQ(opt(p.has_next, p.next_cursor), "3");
    EXPECT_EQ(copies(net, "Inv"), 4u);
    EXPECT_EQ(copies(net, "unused"), 0u);
    EXPECT_TRUE(net.list_subckts("", SubcktSort::Name, page_of(3, "x"))
                    .failed_with(QueryError::Kind::BadArgument));
    SubcktSort sort = SubcktSort::Name;
    QueryError error;
    EXPECT_TRUE(read_subckt_sort("copies", sort, error));
    EXPECT_EQ(sort, SubcktSort::Copies);
    EXPECT_FALSE(read_subckt_sort("size", sort, error));
    // the X line of the `.alter` block is not counted
    EXPECT_EQ(expanded_instances(net.summary()), 8u);
}

TEST(HierQueries, DuplicateSubcktCaveats) {
    // the later definition of a name replaces the earlier one (golden
    // `dup_subckt`: HSPICE rejects the deck), so `inv` has one row
    Net net = load(repo("golden/cases/dup_subckt/deck.sp"));
    std::vector<SubcktRow> invs;
    for (const SubcktRow& r : rows(net)) {
        if (r.name == "inv") invs.push_back(r);
    }
    ASSERT_EQ(invs.size(), 1u);
    EXPECT_EQ(opt(invs[0].has_copies, invs[0].copies), 1u);
    EXPECT_EQ(invs[0].loc.line, 5u);
    EXPECT_EQ(invs[0].devices, 1u);
    const SubcktInfo inv = net.subckt_info("inv").get();
    EXPECT_TRUE(any_holds(inv.caveats, "HSPICE rejects")) << joined(inv.caveats);
    // the X lines and copies come from the last definition
    const Paged<InstanceRef> refs = net.instances_of("inv", Page()).get();
    EXPECT_EQ(refs.total, 1u);
    ASSERT_FALSE(refs.items.empty());
    bool said = false;
    for (const string& c : refs.items[0].caveats)
        said |= contains(c, "HSPICE rejects") && contains(c, "last definition");
    EXPECT_TRUE(said) << joined(refs.items[0].caveats);
}

TEST(HierQueries, AnswerListsAreWhole) {
    // a list inside an answer holds all its items, however many
    const std::size_t n = 600;
    const auto kv = [&](const string& prefix) {
        Names items;
        for (std::size_t k = 0; k < n; ++k)
            items.push_back(prefix + "p" + std::to_string(k) + "=1");
        return joined(items, " ");
    };
    string text = "* t\n.subckt big a " + kv("") + "\n";
    for (std::size_t k = 0; k < n; ++k) {
        const string i = std::to_string(k);
        text += ".param q" + i + "=1\n.param f" + i + "(x)='x+" + i + "'\n";
    }
    for (int k = 0; k < 70; ++k) {
        const string i = std::to_string(k);
        text += "rm" + i + " a 0 rmod" + i + " 1\n.model rmod" + i + " r\n";
    }
    text += "r1 a 0 1 " + kv("e") + "\n.ends\n";
    text += "x1 1 big " + kv("") + "\n";
    TempFolder folder;
    Net net = load_text(folder, "whole", text);
    const SubcktInfo big = net.subckt_info("big").get();
    ASSERT_EQ(big.defaults.size(), n);
    EXPECT_EQ(big.defaults[n - 1].name, "p599");
    ASSERT_EQ(big.params.size(), n);
    EXPECT_EQ(big.params[n - 1].name, "q599");
    ASSERT_EQ(big.funcs.size(), n);
    EXPECT_EQ(big.funcs[n - 1].name, "f599(x)");
    ASSERT_FALSE(big.devices_by_type.empty());
    const DeviceGroup& resistors = big.devices_by_type[0];
    EXPECT_EQ(resistors.type, "resistor");
    EXPECT_EQ(resistors.models.size(), 70u);
    const std::vector<InstanceRef> x = net.instances_of("big", Page()).get().items;
    ASSERT_FALSE(x.empty());
    EXPECT_EQ(x[0].overrides.size(), n);
    EXPECT_EQ(info(net, "x1.r1").params.size(), n + 1);
    EXPECT_EQ(net.resolve_element("x1.r1").get().params.size(), n + 1);
    EXPECT_EQ(net.resolve_element("x1").get().params.size(), n);
}

TEST(HierQueries, EveryPortAndPinIsGiven) {
    // the top cell of a chip: 1300 ports, and an `X` line with as many pins
    const std::size_t n = 1300;
    const auto list = [&](const string& prefix) {
        Names items;
        for (std::size_t k = 0; k < n; ++k)
            items.push_back(prefix + std::to_string(k));
        return items;
    };
    const Names ports = list("p");
    const string text = "* t\n.subckt big " + joined(ports, " ") +
                        "\nm1 p0 p1 p2 p3 nch\n.ends\nx1 " + joined(list("n"), " ") +
                        " big\n.connect n700 n701\n";
    TempFolder folder;
    Net net = load_text(folder, "many_ports", text);
    EXPECT_EQ(net.subckt_info("big").get().ports, ports);

    // a pin of an `X` line has the name of its port, and its own net
    const ElementInfo x1 = info(net, "x1");
    ASSERT_EQ(x1.pins.size(), n);
    for (std::size_t k = 0; k < n; ++k) {
        EXPECT_EQ(x1.pins[k].role, ports[k]);
        EXPECT_EQ(x1.pins[k].net, "n" + std::to_string(k));
    }
    // `.connect` moves one of the two pins to the net of the other
    std::vector<std::size_t> moved;
    for (std::size_t k = 0; k < n; ++k) {
        if (!x1.pins[k].joined_net.empty()) moved.push_back(k);
    }
    ASSERT_EQ(moved.size(), 1u);
    EXPECT_TRUE(moved[0] == 700 || moved[0] == 701) << moved[0];
    EXPECT_TRUE(any_holds(x1.caveats, "`.connect`"));

    // the pins of a device have the roles of its type
    EXPECT_EQ(roles_and_nets(info(net, "x1.m1").pins),
              (Pairs{{"d", "p0"}, {"g", "p1"}, {"s", "p2"}, {"b", "p3"}}));
}

TEST(HierQueries, AlterChangesHaveCaveatsInEveryQuery) {
    TempFolder folder;
    Net net = load_text(folder, "alter_caveats",
                        "* t\n.subckt cell a b\nr1 a b 1k\n.ends\nx1 1 0 cell\nr2 1 0 2k\n"
                        "v1 1 0 1\n.op\n.alter\nr2 1 0 5k\n.alter\n.subckt cell a b\n"
                        "r1 a b 9k\n.ends\n.alter\nx1 1 0 cell\n.end\n");
    const std::vector<string> r2 = net.element_info("r2").get().caveats;
    EXPECT_TRUE(any_holds(r2, "changed by .alter #1")) << joined(r2);
    const std::vector<string> r1 = net.element_info("x1.r1").get().caveats;
    EXPECT_TRUE(any_holds(r1, "defined again by .alter #2")) << joined(r1);
    const std::vector<string> cell = net.subckt_info("cell", all_page()).get().caveats;
    EXPECT_TRUE(any_holds(cell, "defined again by .alter #2")) << joined(cell);
    const std::vector<string> text = net.subckt_text("cell", all_page()).get().caveats;
    EXPECT_TRUE(any_holds(text, "defined again by .alter #2")) << joined(text);
    const std::vector<InstanceRef> inst = net.instances_of("cell", all_page()).get().items;
    ASSERT_FALSE(inst.empty());
    EXPECT_TRUE(any_holds(inst[0].caveats, "changed by .alter #3")) << joined(inst[0].caveats);
    // no `.alter` block: no such caveat
    Net plain = load(repo("golden/cases/hier_counts/deck.sp"));
    EXPECT_FALSE(any_holds(plain.element_info("x1.rmk_blk").get().caveats, ".alter"));
}

TEST(HierQueries, SubcktNamesWithAngleBrackets) {
    TempFolder folder;
    const string deck = write_deck(
        folder, "angle_subckt",
        {{"main.sp", "* t\n.subckt bus<1> a b\nr1 a b 3\n.ends\n.subckt outer a b\n"
                     ".subckt in<2> a b\nr2 a b 4\n.ends\nxi a b in<2>\n.ends\nxb 1 0 bus<1>\n"
                     "xo 1 0 outer\nv1 1 0 1\n.end\n"}});
    Net net = load(deck);
    EXPECT_EQ(net.subckt_info("bus<1>", all_page()).get().name, "bus<1>");
    EXPECT_EQ(net.subckt_text("BUS<1>", all_page()).get().lines.total, 3u);
    EXPECT_EQ(net.instances_of("bus<1>", all_page()).get().total, 1u);
    EXPECT_EQ(net.subckt_info("outer>in<2>", all_page()).get().name, "outer>in<2>");
    EXPECT_EQ(net.subckt_info("in<2>", all_page()).get().name, "outer>in<2>");
    EXPECT_EQ(load_top(deck, "bus<1>").summary().root, "subckt:bus<1>");
    // a qualified name still works, and a wrong one is not found
    EXPECT_TRUE(net.subckt_info("outer>nope", all_page()).failed_with(QueryError::Kind::NotFound));
}

TEST(HierQueries, ElementInfoPinRolesMatchNetInfo) {
    TempFolder folder;
    Net net = load_text(folder, "pin_roles",
                        "* t\n.subckt cell a b c\nr1 a b 1k\nr2 b c 1k\n.ends\nx1 n1 n2 cell\n"
                        "x2 n1 n2 n3 n4 cell\nx3 n1 n2 n3 cell\nx4 n1 n2 nowhere\nr9 n1 0 1\n"
                        ".end\n");
    const auto roles = [&](const string& path) {
        Names out;
        for (const PinNet& p : net.element_info(path).get().pins)
            out.push_back(p.role);
        return out;
    };
    EXPECT_EQ(roles("x1"), (Names{"n1", "n2"}));
    EXPECT_EQ(roles("x2"), (Names{"n1", "n2", "n3", "n4"}));
    EXPECT_EQ(roles("x3"), (Names{"a", "b", "c"}));
    EXPECT_EQ(roles("x4"), (Names{"n1", "n2"}));
    const std::vector<string> x1 = net.element_info("x1").get().caveats;
    EXPECT_TRUE(any_holds(x1, "listed as n1, n2")) << joined(x1);
    const std::vector<string> x4 = net.element_info("x4").get().caveats;
    EXPECT_TRUE(any_holds(x4, "listed as n1, n2")) << joined(x4);
    // net_info names the same pins in the same way
    const NetInfo on_n1 = net.net_info("", "n1", NetView::Logical, all_page()).get();
    for (const Conn& c : on_n1.connections.items) {
        if (c.kind != "instance") continue;
        EXPECT_EQ(c.pin_role, c.element == "x3" ? "a" : "n1") << c.element;
    }
}

TEST(HierQueries, RclLinesReadAsHspiceReadsThem) {
    // `r1 1 0 rval 0.004` with `.param rval=2k` and no `.model rval`: the
    // value, then TC1 (golden `rcl_param_tc`)
    Net net = load(repo("golden/cases/rcl_param_tc/deck.sp"));
    EXPECT_EQ(net.element_info("r1").get().model, "");
    EXPECT_EQ(param_texts(net, "r1"), (Pairs{{"r", "rval"}, {"tc1", "0.004"}}));
    EXPECT_EQ(param_texts(net, "r3"), (Pairs{{"r", "rval"}, {"tc1", "0.004"}, {"tc2", "1e-5"}}));
    EXPECT_EQ(param_texts(net, "r2"), (Pairs{{"r", "rval"}}));
    // `l2 1 12 lval lmod`: the value, then the model (golden `ind_name_model`)
    net = load(repo("golden/cases/ind_name_model/deck.sp"));
    EXPECT_EQ(net.element_info("l2").get().model, "lmod");
    EXPECT_EQ(param_texts(net, "l2"), (Pairs{{"l", "lval"}}));
    // subckt_info gives the same models
    TempFolder folder;
    net = load_text(folder, "rcl_models",
                    "* t\n.param rval=2k\n.model rmod r\n.subckt cell a b\nr1 a b rval 0.004\n"
                    "r2 a b rval r=5k\nr3 a b rmod 1k\n.ends\nx1 1 0 cell\nv1 1 0 1\n.end\n");
    const SubcktInfo cell = net.subckt_info("cell", all_page()).get();
    Names models;
    for (const ElementBrief& e : cell.elements.items)
        models.push_back(e.model);
    EXPECT_EQ(models, (Names{"", "", "rmod"}));
    ASSERT_FALSE(cell.devices_by_type.empty());
    EXPECT_EQ(cell.devices_by_type[0].models, Names{"rmod"});
    EXPECT_EQ(param_texts(net, "x1.r2"), (Pairs{{"r", "rval"}}));
    EXPECT_EQ(net.element_info("x1.r3").get().model, "rmod");
}

// The models that `subckt_info` gives are those that `element_info` gives:
// also of a card in a branch, and none for a card of another type
TEST(HierQueries, ModelsOfADefinitionAsWritten) {
    TempFolder folder;
    Net net = load_text(folder, "written_models",
                        "* t\n.param rval=2k corner=1\n.model rval nmos level=54\n"
                        ".subckt cell a b\n.if (corner==1)\n.model rif r rsh=1\n"
                        "r4 a b rif w=1u l=10u\n.endif\n"
                        "r1 a b rif 1k\nr2 a b rif\nr3 a b rval 0.004\n.ends\nx1 1 0 cell\n.end\n");
    const SubcktInfo cell = net.subckt_info("cell", all_page()).get();
    std::map<string, string> models;
    for (const ElementBrief& e : cell.elements.items) models[e.name] = e.model;
    const std::map<string, string> right = {{"r1", "rif"}, {"r2", "rif"}, {"r3", ""}, {"r4", "rif"}};
    EXPECT_EQ(models, right);
    ASSERT_EQ(cell.devices_by_type.size(), 1u);
    EXPECT_EQ(cell.devices_by_type[0].models, Names{"rif"});
    for (const auto& [name, model] : right) {
        EXPECT_EQ(net.element_info("x1." + name).get().model, model) << name;
    }
}
