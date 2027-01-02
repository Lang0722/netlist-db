// The query `devices` with nets: the devices that are on them, through the ports of every level.
// The answers are compared with the nodes of each device of the flat circuit.
#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "signal_kit.h"

using namespace signal_kit;
using std::string;

namespace {

Devices devices_on(const Net& net, const Texts& nets, const string& path = "",
                   const string& kind = "") {
    return net.devices(path, kind, all_page(), nets).get();
}

// `xldo.mpass d`, `x1.m1 g; s, b`: the path, and the pins on each of the nets
Texts rows(const Devices& answer) {
    Texts texts;
    for (const DeviceRow& row : answer.devices.items) {
        texts.push_back(row.path + " " + joined(row.pins, "; "));
    }
    return texts;
}
Texts paths(const Devices& answer) {
    Texts texts;
    for (const DeviceRow& row : answer.devices.items) texts.push_back(row.path);
    return texts;
}

} // namespace

TEST(QueryDevicesOn, ThroughThePortsOfEveryLevel) {
    const Net chip = load_chip();
    const Devices on = devices_on(chip, {"wl[1]"});
    EXPECT_EQ(on.nets, (Texts{"wl[1]"}));
    // what drives the net in the row of registers, and the cells of the RAM that it opens
    EXPECT_EQ(rows(on), (Texts{"xl1.xf1.xs1.mn d", "xl1.xf1.xs1.mp d", "xl1.xf1.xs2.mn g",
                               "xl1.xf1.xs2.mp g", "xram.xc1_0.ma1 g", "xram.xc1_0.ma2 g",
                               "xram.xc1_1.ma1 g", "xram.xc1_1.ma2 g", "xram.xc1_2.ma1 g",
                               "xram.xc1_2.ma2 g", "xram.xc1_3.ma1 g", "xram.xc1_3.ma2 g"}));
    EXPECT_EQ(devices_on(chip, {"g=wl[1]"}).devices.total, 10u);
    EXPECT_EQ(rows(devices_on(chip, {"d=wl[1]"})), (Texts{"xl1.xf1.xs1.mn d", "xl1.xf1.xs1.mp d"}));
    // by the name that the net has in an instance, and only those in there
    const Devices inside = devices_on(chip, {"bl"}, "xram.xc2_3");
    EXPECT_EQ(inside.nets, (Texts{"xram.bl[3]"}));
    EXPECT_EQ(rows(inside), (Texts{"xram.xc2_3.ma1 d"}));
    EXPECT_EQ(devices_on(chip, {"xram.bl[3]"}).devices.total, 5u);
    EXPECT_EQ(rows(devices_on(chip, {"ck"}, "", "vsource")), (Texts{"vck 1"}));
}

TEST(QueryDevicesOn, OnEachOfMoreNets) {
    const Net chip = load_chip();
    const Devices pass = devices_on(chip, {"d=vreg", "s=vdd"});
    EXPECT_EQ(pass.nets, (Texts{"vreg", "vdd"}));
    EXPECT_EQ(rows(pass), (Texts{"xldo.mpass d; s"}));
    EXPECT_EQ(rows(devices_on(chip, {"vreg", "0"})), (Texts{"rload 1; 2", "cload 1; 2"}));
    EXPECT_EQ(rows(devices_on(chip, {"vdd", "vreg"})), (Texts{"xldo.mpass s, b; d"}));
    EXPECT_EQ(rows(devices_on(chip, {"xl0.xf2.m", "xl0.cki"}, "xl0")), Texts{});
    EXPECT_EQ(rows(devices_on(chip, {"xl0.xf2.m", "xl0.xf2.cn"}, "xl0")),
              (Texts{"xl0.xf2.xt1.mn d; g", "xl0.xf2.xt2.mp d; g"}));
}

// As a search through all the devices says, for every net of two circuits
TEST(QueryDevicesOn, AsTheNodesOfTheDevicesSay) {
    const auto check = [](const Net& net, const Texts& scopes) {
        const std::vector<DeviceRow> all = net.devices("", "", all_page()).get().devices.items;
        std::map<string, Texts> by_net, by_gate;
        for (const DeviceRow& device : all) {
            Texts nodes = device.nodes;
            std::sort(nodes.begin(), nodes.end());
            nodes.erase(std::unique(nodes.begin(), nodes.end()), nodes.end());
            for (const string& node : nodes) by_net[node].push_back(device.path);
            if (device.kind == "mosfet") by_gate[device.nodes[1]].push_back(device.path);
        }
        EXPECT_GT(by_net.size(), 4u);
        for (const auto& [name, want] : by_net) {
            EXPECT_EQ(paths(devices_on(net, {name})), want) << name;
            EXPECT_EQ(paths(devices_on(net, {"g=" + name}, "", "mosfet")), by_gate[name]) << name;
            for (const string& scope : scopes) {
                Texts in_scope;
                for (const string& path : want) {
                    if (path.rfind(scope + ".", 0) == 0) in_scope.push_back(path);
                }
                // (a name that is another net in the instance is asked from the root)
                const Reply<Devices> reply = net.devices(scope, "", all_page(), {name});
                if (!reply.ok || reply.answer.nets != Texts{name}) continue;
                EXPECT_EQ(paths(reply.answer), in_scope) << name << " in " << scope;
            }
        }
    };
    check(load_chip(), {"xl0", "xl1.xf2", "xram", "xldo"});
    TempFolder folder;
    check(load_lines(folder, "odd",
                     ".subckt two a b c\nm1 a a a 0 nch m=3\nx1 a b inv\nr1 b c 1k\n"
                     "c1 c vdd 1p\n.ends\n.subckt out n\nx1 n k vdd two\nx2 k k k two\n.ends\n"
                     "x1 n n m two m=2\nx2 n k n two\nx3 m out\nd1 n 0 dio\nq1 n m 0 npn\n"
                     "xu n m nosuch\nv1 x3.k n 1\n"),
          {"x1", "x3", "x3.x2"});
}

// The subckt that a PDK has around a transistor is one device: its gate is on the net of the pin,
// also where a resistor is between them.
TEST(QueryDevicesOn, WhatIsAroundATransistor) {
    TempFolder folder;
    const Net net = load_lines(folder, "pdk",
                               ".subckt nfet_hv d g s b w=1u\nrg g gi 12\nm0 d gi s b nch w=w "
                               "l=0.5u\nd1 b d dio\n.ends\n"
                               "x1 out in 0 0 nfet_hv w=2u\nx2 out in tail 0 nfet_lv w=2u l=1u\n"
                               "m3 out in tail 0 nch\n");
    EXPECT_EQ(rows(devices_on(net, {"g=in"}, "", "mosfet")), (Texts{"m3 g", "x2 g", "x1.m0 g"}));
    EXPECT_EQ(rows(devices_on(net, {"in"})), (Texts{"m3 g", "x2 g", "x1.rg 1", "x1.m0 g"}));
    EXPECT_EQ(rows(devices_on(net, {"g=in", "s=0"})), (Texts{"x1.m0 g; s"}));
}

// What is between two pins of one net is on it, as a dummy is. But it is no part of the device that
// its subckt, one of a PDK, is
TEST(QueryDevicesOn, ADummy) {
    TempFolder folder;
    const Net net = load_lines(folder, "dummy",
                               ".subckt nwrap d g s b\nm1 d g s b nch\nm2 s g s b nch\n"
                               ".model nch nmos level=1\n.ends\n"
                               ".subckt rpoly a b\nr1 a n 1k\nr2 n b 1k\nr3 b b 1k\n.ends\n"
                               "x1 out in 0 0 nwrap\nx2 out k rpoly\nrk k k 1k\n");
    EXPECT_EQ(rows(devices_on(net, {"out"})), (Texts{"x1.m1 d", "x2.r1 1", "x2.r2 a"}));
    EXPECT_EQ(rows(devices_on(net, {"k"})), (Texts{"rk 1, 2", "x2.r1 b", "x2.r2 2", "x2.r3 1, 2"}));
    EXPECT_EQ(rows(devices_on(net, {"in"})), (Texts{"x1.m1 g", "x1.m2 g"}));
}

// The ports of a subckt around one device do not tell what in it is on a net of all levels
TEST(QueryDevicesOn, ANetOfAllLevelsInsideOfOneDevice) {
    TempFolder folder;
    const Net net = load_lines(folder, "inside",
                               ".subckt nwrap d g s\nm1 d g s 0 nch\n.ends\n"
                               ".subckt rpoly a b\nr1 a n 1k\nr2 n b 1k\nc1 n 0 1f\n.ends\n"
                               "x1 out in k nwrap\nx2 out k rpoly\n");
    EXPECT_EQ(rows(devices_on(net, {"0"})), (Texts{"vdd 2", "x1.m1 b", "x2.c1 2"}));
    EXPECT_EQ(rows(devices_on(net, {"b=0"})), (Texts{"x1.m1 b"}));
    EXPECT_EQ(rows(devices_on(net, {"k", "0"})), (Texts{"x1.m1 s; b"}));
}

// The resistors of an extraction are the net, and not on it.
TEST(QueryDevicesOn, OnANetWithWires) {
    TempFolder folder;
    string lines = ".subckt two in out\nmn n#1 in#1 0 0 nch\nmp n#2 in#2 vdd vdd pch\n"
                   "mm out n#3 0 0 nch\nmq out#1 n#4 vdd vdd pch\n";
    int k = 0;
    for (const char* ends :
         {"n#1 n", "n#2 n", "n n#3", "n n#4", "out#1 out", "in in#1", "in in#2", "in#2 in#3"}) {
        const string number = std::to_string(++k);
        lines += "r" + number + " " + ends + " 1" + number + ".5\n";
    }
    const Net net = load_lines(folder, "wires", lines + ".ends\nx1 a b two\nrb b 0 1k\n");
    EXPECT_EQ(rows(devices_on(net, {"a"})), (Texts{"x1.mn g", "x1.mp g"}));
    const Devices inside = devices_on(net, {"n#3"}, "x1");
    EXPECT_EQ(inside.nets, (Texts{"x1.n"}));
    EXPECT_EQ(rows(inside), (Texts{"x1.mn d", "x1.mp d", "x1.mm g", "x1.mq g"}));
    EXPECT_EQ(rows(devices_on(net, {"b"}, "", "resistor")), (Texts{"rb 1"}));
}

TEST(QueryDevicesOn, PagesNotesAndErrors) {
    const Net chip = load_chip();
    const Texts all = rows(devices_on(chip, {"vdd"}));
    EXPECT_EQ(all.size(), 148u); // the transistors, and the source
    for (const size_t size : {1, 7, 40, 148}) {
        Texts found;
        Page page = page_of_size(size);
        for (;;) {
            const Devices part = chip.devices("", "", page, {"vdd"}).get();
            EXPECT_EQ(part.devices.total, all.size());
            for (const string& row : rows(part)) found.push_back(row);
            if (!part.devices.has_next) break;
            page = page_after(size, part.devices.next_cursor);
        }
        EXPECT_EQ(found, all) << size;
    }
    const Devices none = devices_on(chip, {"g=vreg"});
    EXPECT_EQ(none.devices.total, 0u);
    EXPECT_EQ(none.caveats, (Texts{"4 devices are on the net, but not with the pins that were "
                                   "asked"}));
    EXPECT_TRUE(
        chip.devices("", "", all_page(), {"nosuch"}).failed_with(QueryError::Kind::NotFound));
    EXPECT_TRUE(
        chip.devices("", "", all_page(), {"g="}).failed_with(QueryError::Kind::BadArgument));
    EXPECT_TRUE(
        chip.devices("", "nmos", all_page(), {"vdd"}).failed_with(QueryError::Kind::BadArgument));
}

TEST(QueryDevicesOn, ANetWithAnEqualsSignInItsName) {
    TempFolder folder;
    const Net net =
        load_text(folder, "equals", "* equals\nra k n\\=b 1k\nrb n\\=b 0 1k\nv1 k 0 1\n");
    for (const char* name : {"n\\=b", "n=b", "1=n\\=b"}) {
        EXPECT_EQ(devices_on(net, {name}).devices.total, name[0] == 'n' ? 2u : 1u) << name;
    }
}
