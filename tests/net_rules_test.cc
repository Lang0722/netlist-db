// What net a node name is: the elaborator, the queries and the language
// server read the decks of scripts/hspice_kit/net_rules, and each gives the
// net that HSPICE gives (the listings in that folder).
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "language/deck.h"
#include "language/nets.h"
#include "language/reader.h"
#include "query_kit.h"
#include "spice/circuit.h"
#include "text/chars.h"

using namespace query_kit;
using std::string;

namespace {

// The node of a resistor pin, and the net that HSPICE gives it: `0`, or a
// node of the top level
struct Case {
    const char* deck;
    const char* scope;    // the instance of the resistor
    const char* resistor; // its path
    int pin;
    const char* net;
};

const Case kCases[] = {
    // a port named as a name of ground: every name of ground is the port
    {"nr_port_gnd", "x1", "x1.r1", 2, "q"},
    {"nr_port_gnd", "x1", "x1.r2", 2, "q"},
    {"nr_port_gnd", "x1", "x1.r3", 2, "q"},
    {"nr_port_0", "x1", "x1.r1", 2, "q"},
    {"nr_port_0", "x1", "x1.r2", 2, "q"},
    {"nr_port_gnd_tied", "x1", "x1.r1", 2, "0"},
    {"nr_port_gnd_tied", "x1", "x1.r2", 1, "q"},
    // in an instance below, they are ground again
    {"nr_port_gnd_nested_leaf", "x1", "x1.r1", 2, "q"},
    {"nr_port_gnd_nested_leaf", "x1.x2", "x1.x2.r3", 2, "0"},
    {"nr_port_gnd_nested_leaf", "x1.x2", "x1.x2.r4", 2, "0"},
    {"nr_port_gnd_nested_pass", "x1.x2", "x1.x2.r3", 2, "q"},
    {"nr_port_gnd_nested_pass", "x1.x3", "x1.x3.r3", 2, "q"},
    {"nr_port_gnd_nested_pass", "x1.x2", "x1.x2.r4", 2, "0"},
    // a port joined to a `.global` name or to ground
    {"nr_sub_global_port", "x1", "x1.r1", 1, "a"},
    {"nr_sub_global_port", "x1", "x1.r2", 1, "a"},
    {"nr_sub_port_global", "x1", "x1.r1", 1, "a"},
    {"nr_sub_port_global", "x1", "x1.r2", 1, "a"},
    {"nr_sub_ground_port", "x1", "x1.r1", 1, "a"},
    {"nr_sub_ground_port", "x1", "x1.r2", 2, "a"},
    {"nr_sub_ground_port_nested", "x1", "x1.r2", 2, "a"},
    {"nr_sub_ground_port_nested", "x1.x2", "x1.x2.r3", 2, "0"},
    // a `.connect` of the top level that names a `.global` name
    {"nr_top_two_globals", "", "rt", 1, "g1"},
    {"nr_top_two_globals", "x1", "x1.r2", 1, "g1"},
    {"nr_top_ground_global", "", "rt", 1, "0"},
    {"nr_top_ground_global", "x1", "x1.r1", 2, "0"},
    {"nr_top_local_global", "", "rt", 1, "n"},
    {"nr_top_local_global", "x1", "x1.r1", 1, "g1"},
    {"nr_top_chain_globals", "", "rt", 1, "n"},
    {"nr_top_chain_globals", "", "ru", 1, "n"},
    {"nr_top_chain_globals", "x1", "x1.r1", 1, "g1"},
    {"nr_top_chain_globals", "x1", "x1.r2", 1, "g2"},
};

string deck_path(const char* deck) {
    return repo("scripts/hspice_kit/net_rules/" + string(deck) + "/deck.sp");
}

string query_net(const Net& net, string scope, string node) {
    for (int step = 0; step < 5; ++step) {
        const Reply<NetInfo> info = net.net_info(scope, node, NetView::Logical, all_page());
        EXPECT_TRUE(info.ok) << info.error.message;
        if (!info.ok || info.answer.is_ground) return "0";
        if (!info.answer.is_port) return spice::ascii_lower(info.answer.net);
        const NetTrace up = net.trace_net(scope, node, TraceDir::Up, 1, all_page()).get();
        if (up.hops.items.empty()) return "no net above " + node;
        scope = up.hops.items[0].to_scope;
        node = up.hops.items[0].to_net;
    }
    return "too deep";
}

string language_net(spice::language::Reader& reader, std::uint32_t level, const string& node) {
    spice::language::Net net = spice::language::net_of(reader, level, node);
    for (int step = 0; step < 5; ++step) {
        std::size_t more = 0;
        const std::vector<spice::language::Hop> up = spice::language::up(reader, net, more);
        if (net.global || up.empty()) return net.key;
        net = up[0].net;
    }
    return "too deep";
}

} // namespace

TEST(NetRules, EveryReaderGivesTheNetOfHspice) {
    for (const Case& c : kCases) {
        SCOPED_TRACE(string(c.deck) + " " + c.resistor + " pin " + std::to_string(c.pin));
        const spice::Deck deck = spice::parse_deck({deck_path(c.deck)});
        const spice::Netlist netlist = spice::build_netlist(deck);
        spice::Circuit circuit;
        ASSERT_TRUE(spice::elaborate(netlist, spice::ElabOptions(), circuit));
        const spice::ResistorDevice* found = nullptr;
        for (const spice::ResistorDevice& r : circuit.resistors) {
            const string above = circuit.instance_path(r.instance);
            const string path = (above.empty() ? above : above + ".") + string(r.name());
            if (path == c.resistor) found = &r;
        }
        ASSERT_NE(found, nullptr);
        EXPECT_EQ(circuit.node_name(c.pin == 1 ? found->n1 : found->n2), c.net) << "elaborator";

        const spice::Passive& line = found->line->passive();
        const string node(found->line->text(c.pin == 1 ? line.n1 : line.n2));
        EXPECT_EQ(query_net(load(deck_path(c.deck)), c.scope, node), c.net) << "queries";

        spice::language::DeckOptions options;
        options.path = deck_path(c.deck);
        const auto opened = spice::language::LanguageDeck::load(options);
        opened->evaluate();
        spice::language::Reader& reader = opened->reader();
        reader.begin_answer();
        const spice::SubcktDef* def = circuit.instances[found->instance].def;
        std::uint32_t level = 0;
        const auto& sources = opened->document().sources;
        while (def != nullptr && (sources[level].subckt == nullptr ||
                                  sources[level].subckt->name() != def->name())) {
            ++level;
        }
        EXPECT_EQ(language_net(reader, level, node), c.net) << "language server";
    }
}

// The uses of a net that a top-level `.connect` names in two ways
TEST(NetRules, UsesOfTwoJoinedGlobalNames) {
    spice::language::DeckOptions options;
    options.path = deck_path("nr_top_two_globals");
    const auto opened = spice::language::LanguageDeck::load(options);
    opened->evaluate();
    spice::language::Reader& reader = opened->reader();
    reader.begin_answer();
    const spice::language::Net net = spice::language::net_of(reader, 0, "g1");
    // `x1.r1`, `x1.r2`, `v1` and `rt`; a `.connect` line has its own sites
    EXPECT_GE(spice::language::net_places(reader, net).size(), 4u);
    const Net queries = load(deck_path("nr_top_two_globals"));
    const NetInfo below = queries.net_info("x1", "g2", NetView::Logical, all_page()).answer;
    EXPECT_EQ(below.net, "g1");
    EXPECT_EQ(pins(below), (Pairs{{"r1", "1"}, {"r2", "1"}}));
    EXPECT_TRUE(any_holds(below.caveats, "joins the `.global` name `g2` to `g1`"));
}

TEST(NetRules, CaveatsSayWhereANameIsNotTheNetOfEveryLevel) {
    const Net port = load(deck_path("nr_port_gnd"));
    const NetInfo gnd = port.net_info("x1", "0", NetView::Logical, all_page()).answer;
    EXPECT_TRUE(gnd.is_port);
    EXPECT_FALSE(gnd.is_ground);
    EXPECT_TRUE(any_holds(gnd.caveats, "not ground (decks `nr_port_gnd`"));
    const Net top = load(deck_path("nr_top_local_global"));
    const NetInfo local = top.net_info("", "g1", NetView::Logical, all_page()).answer;
    EXPECT_EQ(local.net, "n");
    EXPECT_FALSE(local.is_global);
    EXPECT_TRUE(any_holds(local.caveats, "is this net at the top level only"));
}
