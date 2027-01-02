// The query `devices`: the devices of the flat circuit, one by one. Their values are those of
// the circuit (elab_test.cc).
#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "query_kit.h"

using namespace query_kit;
using std::string;

namespace {

constexpr const char* kDeck = "* the devices\n"
                              ".option scale=1u\n"
                              ".model nch nmos level=54\n"
                              ".subckt inv A y w=2\n"
                              "Mn y A 0 0 nch w=w l=1 ad='w*2' m=2\n"
                              "C1 y mid 1f\n"
                              ".ends\n"
                              ".subckt pair a y\n"
                              "X1 a n inv\n"
                              "X2 n y inv w=4 m=5\n"
                              "R1 a n '1k*(1+v(a,n))' tc1=0.5\n"
                              ".ends\n"
                              "Xp IN out pair m=3\n"
                              "Xq in out b 0 sky130_fd_pr__nfet_01v8 W=1 l=0.5 kind=fast\n"
                              "V1 in 0 dc 1 ac 1 90 pulse(0 1 0 1n 1n 5n 10n)\n"
                              "E1 e 0 in 0 2\nF1 f 0 V1 3\n"
                              "L1 a 0 1n\nL2 b 0 2n\nK1 L1 L2 0.5\n"
                              "Q1 a b e qm\n"
                              ".end\n";

std::vector<string> paths_of(const std::vector<DeviceRow>& rows) {
    std::vector<string> paths;
    for (const DeviceRow& row : rows) paths.push_back(row.path);
    return paths;
}

// The JSON of the device `path`
string row_of(const Net& net, const string& path) {
    const string all = to_json(net.devices("", "", all_page()).get());
    const std::size_t at = all.find("{\"path\":\"" + path + "\"");
    if (at == string::npos) return "no device `" + path + "`";
    const std::size_t next =
        std::min(all.find(",{\"path\":", at), all.find("}],\"total\"", at) + 1);
    return all.substr(at, next - at);
}

} // namespace

TEST(QueryDevices, EachDeviceWithItsValues) {
    TempFolder folder;
    const Net net = load_text(folder, "deck", kDeck);
    // the root first, its devices by type; then each instance, one before those in it
    EXPECT_EQ(paths_of(net.devices("", "", all_page()).get().devices.items),
              (std::vector<string>{"l1", "l2", "v1", "q1", "e1", "f1", "k1", "xq", "xp.r1",
                                   "xp.x1.c1", "xp.x1.mn", "xp.x2.c1", "xp.x2.mn"}));
    EXPECT_EQ(row_of(net, "xp.x2.mn"),
              "{\"path\":\"xp.x2.mn\",\"kind\":\"mosfet\",\"nodes\":[\"out\",\"xp.n\",\"0\",\"0\"],"
              "\"model\":\"nch\",\"model_type\":\"nmos\",\"m\":3e1,"
              "\"params\":{\"l\":1e-6,\"w\":4e-6,\"nf\":1e0,\"ad\":8e-12}}");
    EXPECT_EQ(row_of(net, "xp.x1.c1"),
              "{\"path\":\"xp.x1.c1\",\"kind\":\"capacitor\",\"nodes\":[\"xp.n\",\"xp.x1.mid\"],"
              "\"model\":null,\"model_type\":null,\"m\":3e0,\"params\":{\"c\":1e-15}}");
    // a text is what a simulator computes, with the names of the instance
    EXPECT_EQ(row_of(net, "xp.r1"),
              "{\"path\":\"xp.r1\",\"kind\":\"resistor\",\"nodes\":[\"in\",\"xp.n\"],"
              "\"model\":null,\"model_type\":null,\"m\":3e0,"
              "\"params\":{\"tc1\":5e-1,\"r\":\"1000*(1+v(a,n))\"}}");
    EXPECT_EQ(row_of(net, "v1"),
              "{\"path\":\"v1\",\"kind\":\"vsource\",\"nodes\":[\"in\",\"0\"],"
              "\"model\":null,\"model_type\":null,\"m\":1e0,"
              "\"params\":{\"dc\":1e0,\"ac\":1e0,\"acphase\":9e1},"
              "\"function\":\"pulse\",\"values\":[0e0,1e0,0e0,1e-9,1e-9,5e-9,1e-8]}");
    // a model with no card, and a subckt with no definition
    EXPECT_EQ(row_of(net, "q1"), "{\"path\":\"q1\",\"kind\":\"bjt\",\"nodes\":[\"a\",\"b\",\"e\"],"
                                 "\"model\":\"qm\",\"model_type\":null,\"m\":1e0,\"params\":{}}");
    EXPECT_EQ(row_of(net, "xq"),
              "{\"path\":\"xq\",\"kind\":\"instance\",\"nodes\":[\"in\",\"out\",\"b\",\"0\"],"
              "\"model\":\"sky130_fd_pr__nfet_01v8\",\"model_type\":null,\"m\":1e0,"
              "\"params\":{\"w\":1e0,\"l\":5e-1,\"kind\":\"fast\"}}");
}

TEST(QueryDevices, WhatControlsADevice) {
    TempFolder folder;
    const Net net = load_text(folder, "deck",
                              "* t\n.subckt s a\nV1 a 0 1\nF1 b 0 V1 3\nF2 b 0 poly(1) V1 1 2\n"
                              "E1 c 0 a 0 2\nG1 c 0 cur='v(a)*2'\nL1 a 0 1n\nX1 a in\n"
                              "K1 L1 X1.L1 0.5\nF3 b 0 nosuch 1\n.ends\n"
                              ".subckt in a\nL1 a 0 1n\n.ends\nXs n s\n.end\n");
    const auto end_of = [&](const string& path) {
        const string row = row_of(net, path);
        return row.substr(std::min(row.size(), row.find("\"m\":")));
    };
    EXPECT_EQ(end_of("xs.f1"), "\"m\":1e0,\"params\":{},\"form\":\"linear\",\"values\":[3e0],"
                               "\"controls\":[\"xs.v1\"]}");
    EXPECT_EQ(end_of("xs.f2"), "\"m\":1e0,\"params\":{},\"form\":\"poly\",\"values\":[1e0,2e0],"
                               "\"controls\":[\"xs.v1\"]}");
    EXPECT_EQ(end_of("xs.f3"), "\"m\":1e0,\"params\":{},\"form\":\"linear\",\"values\":[1e0],"
                               "\"controls\":[null]}");
    EXPECT_EQ(row_of(net, "xs.e1"),
              "{\"path\":\"xs.e1\",\"kind\":\"e\",\"nodes\":[\"xs.c\",\"0\",\"n\",\"0\"],"
              "\"model\":null,\"model_type\":null,\"m\":1e0,\"params\":{},\"form\":\"linear\","
              "\"values\":[2e0]}");
    EXPECT_EQ(end_of("xs.g1"), "\"m\":1e0,\"params\":{\"cur\":\"v(a)*2\"},"
                               "\"form\":\"behavioral\"}");
    EXPECT_EQ(end_of("xs.k1"),
              "\"m\":1e0,\"params\":{\"k\":5e-1},\"controls\":[\"xs.l1\",\"xs.x1.l1\"]}");
}

TEST(QueryDevices, CoresAndListsOfNumbers) {
    TempFolder folder;
    const Net net = load_text(folder, "deck",
                              "* t\nV1 a 0 1 hb 1 0 1 1 snac 2\nC1 a b infinity\n"
                              "L1 a b poly 1n 2n\nL2 b 0 nt=10\n"
                              "L3 a 0 b 0 e 0 transformer_nt=(1,2,3)\n"
                              "E1 e 0 laplace a 0 1 / 1 2n\n"
                              "K1 L2 L1 mc\n.model mc core ms=1e6\n.end\n");
    const auto end_of = [&](const string& path) {
        const string row = row_of(net, path);
        return row.substr(std::min(row.size(), row.find("\"params\":")));
    };
    EXPECT_EQ(end_of("v1"), "\"params\":{\"dc\":1e0,\"hb\":[1e0,0e0,1e0,1e0],\"snac\":[2e0]}}");
    EXPECT_EQ(end_of("c1"), "\"params\":{\"c\":\"infinity\"}}");
    EXPECT_EQ(end_of("l1"), "\"params\":{\"l\":1e-9,\"poly\":[1e-9,2e-9]}}");
    EXPECT_EQ(end_of("l3"), "\"params\":{\"transformer_nt\":[1e0,2e0,3e0]}}");
    EXPECT_EQ(end_of("e1"), "\"params\":{},\"form\":\"laplace\",\"values\":[1e0,1e0,2e-9],"
                            "\"denominator\":1}");
    EXPECT_EQ(end_of("k1"), "\"params\":{},\"controls\":[\"l2\",\"l1\"]}");
    EXPECT_EQ(net.resolve_model("k1", {}, all_page()).get().card.name, "mc");
    const ElementParams c1 = net.resolve_element("c1").get();
    ASSERT_EQ(c1.params.size(), 1u);
    EXPECT_FALSE(c1.params[0].has_value);
    EXPECT_EQ(c1.params[0].unresolved, "the value is infinity");
}

// A page starts at any device, without a walk to it
TEST(QueryDevices, Pages) {
    TempFolder folder;
    const Net net = load_text(folder, "deck", kDeck);
    const Devices all = net.devices("", "", all_page()).get();
    ASSERT_EQ(all.devices.total, 13u);
    EXPECT_FALSE(all.devices.has_next);
    for (std::size_t size = 1; size < 15; ++size) {
        std::vector<string> found;
        Page page = page_of_size(size);
        for (;;) {
            const Devices part = net.devices("", "", page).get();
            EXPECT_EQ(part.devices.total, 13u);
            for (const string& path : paths_of(part.devices.items)) found.push_back(path);
            if (!part.devices.has_next) break;
            ASSERT_EQ(part.devices.items.size(), size);
            page = page_after(size, part.devices.next_cursor);
        }
        EXPECT_EQ(found, paths_of(all.devices.items)) << size;
    }
    EXPECT_TRUE(net.devices("", "", page_after(5, "13")).get().devices.items.empty());
    EXPECT_TRUE(net.devices("", "", page_after(5, "x")).failed_with(QueryError::Kind::BadArgument));
}

TEST(QueryDevices, OfOneInstanceAndOfOneKind) {
    TempFolder folder;
    const Net net = load_text(folder, "deck", kDeck);
    const auto paths = [&](const string& path, const string& kind) {
        return paths_of(net.devices(path, kind, all_page()).get().devices.items);
    };
    using Paths = std::vector<string>;
    EXPECT_EQ(paths("XP.x2", ""), (Paths{"xp.x2.c1", "xp.x2.mn"}));
    EXPECT_EQ(paths("xp", "Mosfet"), (Paths{"xp.x1.mn", "xp.x2.mn"}));
    EXPECT_EQ(paths("", "instance"), (Paths{"xq"}));
    EXPECT_EQ(paths("", "e"), (Paths{"e1"}));
    EXPECT_EQ(paths("xp", "f"), Paths{});
    const Devices part = net.devices("xp", "mosfet", page_after(1, "1")).get();
    EXPECT_EQ(paths_of(part.devices.items), (Paths{"xp.x2.mn"}));
    EXPECT_EQ(part.devices.total, 2u);
    EXPECT_EQ(part.devices.items[0].m, 30.0);

    const QueryError no_kind = net.devices("", "nmos", all_page()).err();
    EXPECT_EQ(no_kind.kind, QueryError::Kind::BadArgument);
    EXPECT_TRUE(contains(no_kind.message, "kind `nmos` is not one of `resistor`"))
        << no_kind.message;
    EXPECT_TRUE(net.devices("xz", "", all_page()).failed_with(QueryError::Kind::NotFound));
    const string device = net.devices("xp.x1.mn", "", all_page()).err().message;
    EXPECT_TRUE(contains(device, "`xp.x1.mn` is a mosfet, not a subckt instance")) << device;
    const string box = net.devices("xq", "", all_page()).err().message;
    EXPECT_TRUE(contains(box, "has no visible definition")) << box;
}

// From a subckt as the root, and a deck of definitions alone
TEST(QueryDevices, TheRoot) {
    TempFolder folder;
    const string path = write_deck(folder, "lib",
                                   {{"main.sp", "* t\n.subckt a p\nR1 p 0 1\nX1 p b\n.ends\n"
                                                ".subckt b p\nR2 p q 2\n.ends\n.end\n"}});
    const Devices a = load_top(path, "a").devices("", "", all_page()).get();
    EXPECT_EQ(paths_of(a.devices.items), (std::vector<string>{"r1", "x1.r2"}));
    EXPECT_EQ(a.devices.items[1].nodes, (std::vector<string>{"p", "x1.q"}));
    EXPECT_TRUE(a.caveats.empty()) << joined(a.caveats);
    const Devices none = load(path).devices("", "", all_page()).get();
    EXPECT_EQ(none.devices.total, 0u);
    EXPECT_TRUE(any_holds(none.caveats, "definitions alone")) << joined(none.caveats);
}

// What the list does not have, or what is not sure in it
TEST(QueryDevices, Caveats) {
    TempFolder folder;
    const auto caveats = [&](const string& name, const string& text) {
        return joined(load_text(folder, name, text).devices("", "", Page()).get().caveats);
    };
    EXPECT_EQ(caveats("good", "* t\nR1 a 0 1\n.end\n"), "");
    EXPECT_EQ(caveats("errors", "* t\nR1 a 0 'nope'\nR2 a 0 1 m='nope'\n"
                                "V1 a 0 0 pwl pwlfile='f'\n.end\n"),
              "the circuit has 1 error and 1 warning (query `diagnostics`): a value that cannot be "
              "computed is not in `params`");
    EXPECT_EQ(caveats("alter", "* t\nR1 a 0 1\n.alter\nR1 a 0 2\n.alter\nR1 a 0 3\n.end\n"),
              "the devices are those of the first run: the deck has 2 `.alter` blocks");
}
