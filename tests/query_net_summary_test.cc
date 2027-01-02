// The query `net_summary`: what is on a net. The numbers are compared with the list of all devices.
#include <gtest/gtest.h>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "signal_kit.h"

using namespace signal_kit;
using std::string;

namespace {

NetSummary summary_of(const Net& net, const string& scope, const string& name) {
    return net.net_summary(scope, name, all_page()).get();
}
Texts parts(const NetSummary& summary) { return texts_of(summary.parts.items); }

using Counts = std::map<string, std::uint64_t>; // of pins, by `mosfet nch g`

// The pins on each net, from the nodes of each device
std::map<string, Counts> counted(const Net& net) {
    std::map<string, std::vector<string>> names;
    names["mosfet"] = {"d", "g", "s", "b"};
    names["bjt"] = {"c", "b", "e", "s"};
    names["diode"] = {"p", "n"};
    names["instance"] = {"n1", "n2"};
    std::map<string, Counts> counts;
    for (const DeviceRow& device : net.devices("", "", all_page()).get().devices.items) {
        for (size_t k = 0; k < device.nodes.size(); ++k) {
            const auto known = names.find(device.kind);
            const string pin = known != names.end() ? known->second[k] : std::to_string(k + 1);
            string kind = device.kind;
            if (!device.model.empty()) kind += " " + device.model;
            ++counts[device.nodes[k]][kind + " " + pin];
        }
    }
    return counts;
}

// What is not right in `summary` when its pins are to be `want`
string wrong_in(const NetSummary& summary, const Counts& want) {
    Counts got;
    std::uint64_t pins = 0, in_parts = 0;
    for (const NetPins& row : summary.devices) {
        got[row.kind + (row.model.empty() ? "" : " ") + row.model + " " + row.pin] += row.count;
        pins += row.count;
    }
    for (const NetPart& part : summary.parts.items) in_parts += part.pins * part.count;
    if (got != want) return "the pins by kind";
    if (pins != summary.pins) return "the number of pins";
    if (in_parts != summary.pins) return "the pins of the parts";
    return "";
}

} // namespace

TEST(QueryNetSummary, ASupplyByDeviceCellAndBlock) {
    const Net chip = load_chip();
    const NetSummary vdd = summary_of(chip, "", "vdd");
    EXPECT_EQ(vdd.net, "vdd");
    EXPECT_EQ(vdd.supply, "power");
    EXPECT_EQ(vdd.pins, 263u);
    EXPECT_FALSE(vdd.has_outside);
    EXPECT_EQ(texts_of(vdd.devices),
              (Texts{"mosfet pch b 147", "mosfet pch s 115", "vsource 1 1"}));
    EXPECT_EQ(vdd.devices[0].first, "xl0.xb1.mp");
    // the cells that are one step for a signal, and not the blocks that have them
    EXPECT_EQ(texts_of(vdd.cells), (Texts{"bit vdd 16", "inv vdd 8", "nd2 vdd 8", "ff vdd 8"}));
    EXPECT_EQ(vdd.cells[3].first, "xl0.xf0");
    EXPECT_EQ(vdd.level, "");
    EXPECT_EQ(parts(vdd), (Texts{"xram ram vdd 88", "xl0 lane vdd 84", "xl1 lane vdd 84",
                                 "xldo ldo vdd 6", "vdd vsource 1 1"}));
    EXPECT_EQ(summary_of(chip, "", "0").supply, "ground");

    // in one block, and how many pins are outside of it
    const NetSummary lane = summary_of(chip, "xl0", "vdd");
    EXPECT_EQ(lane.pins, 84u);
    EXPECT_TRUE(lane.has_outside);
    EXPECT_EQ(lane.outside, 179u);
    EXPECT_EQ(lane.level, "xl0");
    EXPECT_EQ(parts(lane),
              (Texts{"xl0.xf{i} ff vdd 16 for i=0..3", "xl0.xn{i} nd2 vdd 4 for i=0..3",
                     "xl0.xb1 inv vdd 2", "xl0.xb2 inv vdd 2"}));
}

TEST(QueryNetSummary, ASignalWithWhatDrivesIt) {
    const Net chip = load_chip();
    const NetSummary word = summary_of(chip, "", "wl[0]");
    EXPECT_EQ(word.supply, "");
    EXPECT_EQ(word.pins, 12u);
    EXPECT_EQ(texts_of(word.devices), (Texts{"mosfet nch g 9", "mosfet nch d 1", "mosfet pch d 1",
                                             "mosfet pch g 1"}));
    EXPECT_EQ(texts_of(word.cells), (Texts{"bit wl 4", "ff q 1 drives"}));
    EXPECT_EQ(parts(word), (Texts{"xram ram wl[0] 8", "xl1 lane q[0] 4"}));
    // in one block only: the lines of that block, by a name from the root or from it
    const NetSummary bit_line = summary_of(chip, "", "xram.bl[1]");
    EXPECT_EQ(bit_line.level, "xram");
    EXPECT_EQ(parts(bit_line),
              (Texts{"xram.xc{i}_1 bit bl 1 for i=0..3", "xram.mp1 mosfet pch d 1"}));
    EXPECT_EQ(parts(summary_of(chip, "xram", "bl[1]")), parts(bit_line));
    // and the devices beside the block
    EXPECT_EQ(parts(summary_of(chip, "", "vreg")),
              (Texts{"rload resistor 1 1", "cload capacitor 1 1", "xldo.r1 resistor 1 1",
                     "xldo.mpass mosfet pch d 1"}));
}

TEST(QueryNetSummary, AsManyPinsAsTheDevicesHave) {
    const auto check = [](const Net& net) {
        const std::map<string, Counts> counts = counted(net);
        EXPECT_GT(counts.size(), 4u);
        for (const auto& [name, want] : counts) {
            EXPECT_EQ(wrong_in(summary_of(net, "", name), want), "") << name;
        }
    };
    const Net chip = load_chip();
    check(chip);
    TempFolder folder;
    // pins that are joined, blocks with two nodes on the net, `m=`, a global net, no model
    check(load_lines(folder, "odd",
                     ".subckt two a b c\nm1 a a a 0 nch m=3\nx1 a b inv\nr1 b c 1k\n"
                     "c1 c vdd 1p\n.ends\n"
                     "x1 n n m two m=2\nx2 n k n two\nx3 m k vdd two\nd1 n 0 dio\n"
                     "q1 n m 0 npn\nxu n m nosuch\n"));
    // in each block the pins in it and those outside are all
    for (const char* scope :
         {"xl0", "xl1", "xram", "xldo", "xl0.xf2", "xl1.xf2.xt2", "xram.xc1_2"}) {
        for (const char* name : {"vdd", "0"}) {
            const NetSummary all = summary_of(chip, "", name);
            const NetSummary part = summary_of(chip, scope, name);
            EXPECT_EQ(part.pins + part.outside, all.pins) << scope << " " << name;
            EXPECT_LT(part.pins, all.pins) << scope << " " << name;
        }
    }
}

// What joins two nodes is a wire: a source of 0 V, a resistor of an extraction.
TEST(QueryNetSummary, TheNamesAndTheWiresOfANet) {
    TempFolder folder;
    string lines = "vss vss 0 0\nx1 a b inv\nr0 a vss 1k\n.subckt two in out\n"
                   "mn n#1 in 0 0 nch\nmp n#2 in vdd vdd pch\n"
                   "r1 n#1 n 11.5\nr2 n#2 n 12.5\nr3 n n#3 13.5\nr4 n n#4 14.5\n"
                   "mm out n#3 0 0 nch\nmq out#1 n#4 vdd vdd pch\nr5 out#1 out 15.5\n"
                   "r6 in in#1 16.5\nr7 in#1 in#2 17.5\nr8 in#2 in#3 18.5\n.ends\nx2 b c two\n";
    const Net net = load_lines(folder, "wires", lines);
    const NetSummary ground = summary_of(net, "", "vss");
    EXPECT_EQ(ground.net, "0");
    EXPECT_EQ(ground.names, (Texts{"vss"}));
    EXPECT_EQ(ground.caveats[0], "`vss` is one net with `0`: a wire joins them (a source of 0 V, "
                                 "or a resistor of an extraction)");
    const NetSummary wired = summary_of(net, "x2", "n#3");
    EXPECT_EQ(wired.net, "x2.n");
    EXPECT_EQ(wired.names, (Texts{"x2.n#{1..4}"}));
    EXPECT_EQ(wired.wires, 4u);
    EXPECT_EQ(wired.pins, 4u);
    EXPECT_EQ(parts(wired), (Texts{"x2.mn mosfet nch d 1", "x2.mp mosfet pch d 1",
                                   "x2.mm mosfet nch g 1", "x2.mq mosfet pch g 1"}));
}

// The nets as the netlist has them: a source of 0 V is a device between two of them there
TEST(QueryNetSummary, AsWritten) {
    TempFolder folder;
    const Net net = load_lines(folder, "meter",
                               "vss vss 0 0\nx1 a b inv\nr0 a vss 1k\nmb c a vss vss nch\n");
    NetSummary ground;
    QueryError error;
    ASSERT_TRUE(net_summary(net.session(), "", "vss", all_page(), ground, error, true))
        << error.message;
    EXPECT_EQ(ground.net, "vss");
    EXPECT_EQ(ground.names, Texts{});
    EXPECT_EQ(parts(ground), (Texts{"mb mosfet nch s, b 2", "r0 resistor 2 1", "vss vsource 1 1"}));
    EXPECT_EQ(summary_of(net, "", "vss").net, "0");
}

// A subckt that is one device has the pins of one for what is around it, whatever is in it. And what
// is between two pins of a net is on it, unless it is a wire of an extraction
TEST(QueryNetSummary, OutsideOfASubcktThatIsOneDevice) {
    TempFolder folder;
    const Net net = load_lines(folder, "fingers",
                               ".subckt nwrap d g s b\nm1 d g s b nch\nm2 d g s b nch\n"
                               "m3 d g s b nch\nrdummy d d 1k\n.ends\n"
                               ".subckt twice a\nx1 a a 0 0 nwrap\n.ends\n"
                               "x1 out in 0 0 nwrap\nx2 out twice\nr1 out 0 1k\n");
    const auto pins = [&](const string& scope, const string& name) {
        const NetSummary summary = summary_of(net, scope, name);
        return std::to_string(summary.pins) + " and " + std::to_string(summary.outside);
    };
    EXPECT_EQ(pins("", "out"), "4 and 0"); // x1 d, x2.x1 d and g, r1
    EXPECT_EQ(pins("x1", "d"), "5 and 3");
    EXPECT_EQ(pins("x2", "a"), "2 and 2");
    EXPECT_EQ(pins("x2.x1", "d"), "8 and 2");
}

TEST(QueryNetSummary, ManyLinesAreOneRow) {
    TempFolder folder;
    string lines = "rsrc vdd n 1k\n";
    // an array, and names in which no few ranges are
    for (int k = 0; k < 600; ++k) {
        const int number = (k * 7919) % 9973;
        lines += "xa" + std::to_string(k) + " n y" + std::to_string(k) + " inv\n";
        lines += "xb" + std::to_string(number) + " n m z" + std::to_string(number) + " nd2\n";
    }
    const Net net = load_lines(folder, "many", lines);
    const NetSummary summary = summary_of(net, "", "n");
    EXPECT_EQ(summary.pins, 2401u);
    EXPECT_EQ(texts_of(summary.cells), (Texts{"inv a 600", "nd2 a 600"}));
    ASSERT_EQ(summary.parts.items.size(), 3u);
    EXPECT_EQ(text_of(summary.parts.items[0]), "xa{i} inv a 2 for i=0..599");
    EXPECT_EQ(text_of(summary.parts.items[1]), "xb0 nd2 a 2"); // (the first one)
    EXPECT_EQ(summary.parts.items[1].count, 600u);
    EXPECT_EQ(text_of(summary.parts.items[2]), "rsrc resistor 2 1");
}

TEST(QueryNetSummary, TheBusOfABlockOnOneNet) {
    TempFolder folder;
    const Net net = load_lines(folder, "bus",
                               ".subckt blk a[0] a[1] a[2] a[3] en y\n"
                               "x0 a[0] n0 inv\nx1 a[1] n1 inv\nx2 a[2] n2 inv\nx3 a[3] n3 inv\n"
                               "xn n0 en y nd2\n.ends\n"
                               "xb n n n n n q blk\nxc n n n n e1 r blk\nxd n n n n e2 s blk\n");
    EXPECT_EQ(parts(summary_of(net, "", "n")),
              (Texts{"xb blk a[{0..3}], en 10", "xc blk a[{0..3}] 8", "xd blk a[{0..3}] 8"}));
}

TEST(QueryNetSummary, PagesAndErrors) {
    const Net chip = load_chip();
    const Texts all = parts(summary_of(chip, "", "vdd"));
    for (const size_t size : {1, 2, 5, 9}) {
        Texts found;
        Page page = page_of_size(size);
        for (;;) {
            const NetSummary part = chip.net_summary("", "vdd", page).get();
            EXPECT_EQ(part.pins, 263u); // of the whole net
            EXPECT_EQ(part.parts.total, all.size());
            for (const string& text : parts(part)) found.push_back(text);
            if (!part.parts.has_next) break;
            page = page_after(size, part.parts.next_cursor);
        }
        EXPECT_EQ(found, all) << size;
    }
    EXPECT_TRUE(chip.net_summary("", "nosuch").failed_with(QueryError::Kind::NotFound));
    EXPECT_TRUE(chip.net_summary("xz", "vdd").failed_with(QueryError::Kind::NotFound));
}
