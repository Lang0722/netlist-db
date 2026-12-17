// The DSPF files of the engine (src/dspf): an included DSPF given to its
// definition, its parasitic lines, the logical net of a node, paths through
// the levels it flattens, and the files of `.option sim_dspf`.
#include <gtest/gtest.h>

#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "dspf/files.h"
#include "dspf/logical.h"
#include "dspf/terminal.h"
#include "hier/path.h"
#include "hier/roots.h"
#include "spice/levels.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "temp_folder.h"

using namespace spice;
using namespace spice::dspf;

namespace {

const std::string kRepo = SPICE_REPO_DIR;

// A netlist with its top level and its DSPF files. (It points into the deck.)
struct Built {
    Deck deck;
    Netlist netlist;
    std::unique_ptr<TopLevel> top;
    std::unique_ptr<DspfFiles> dspf;
};

// `supply`: the parser reads the DSPF files without their parasitic lines
std::unique_ptr<Built> build(const std::string& path, bool supply = false) {
    auto built = std::make_unique<Built>();
    IncludedReads reads;
    ParseOptions options;
    if (supply) {
        options.supply = [&](const std::string& file, SuppliedText& text) {
            return reads.supply(file, text);
        };
    }
    built->deck = parse_deck({path}, options);
    built->netlist = build_netlist(built->deck);
    built->top = std::make_unique<TopLevel>(top_level(built->netlist));
    built->dspf = std::make_unique<DspfFiles>(built->netlist, *built->top, nullptr, reads.take());
    return built;
}

const SubcktDef* def_named(const Netlist& netlist, const std::string& name) {
    FoundDefinition found = find_definition(netlist, name);
    EXPECT_EQ(found.result, FoundDefinition::Result::Found) << name;
    return found.def;
}

std::string names(const std::vector<std::string_view>& list) {
    std::string text;
    for (std::string_view name : list) text += (text.empty() ? "" : " ") + std::string(name);
    return text;
}

std::string names(const std::vector<std::string>& list) {
    return names(std::vector<std::string_view>(list.begin(), list.end()));
}

// The kit deck of `dspf_hier` that includes `top.dspf` as the netlist of `top`
std::string flattened_deck(const TempFolder& folder) {
    const std::string kit = kRepo + "/scripts/hspice_kit/dspf_hier/hier_missing_instance/";
    std::filesystem::copy_file(kit + "top.dspf", folder.file("top.dspf"));
    return folder
        .write("deck.sp", "* flattened\n.include 'top.dspf'\n.model nch nmos level=1\n"
                          ".model pch pmos level=1\nxtop in out vdd 0 top\n.end\n")
        .string();
}

} // namespace

TEST(DspfEngine, IncludedBlocksGoToTheirDefinition) {
    for (bool supply : {false, true}) {
        auto built = build(kRepo + "/golden/cases/dspf_included/deck.sp", supply);
        const SubcktDef* inv = def_named(built->netlist, "inv");
        ASSERT_EQ(built->dspf->included_files().size(), 1u);
        EXPECT_EQ(built->dspf->included_files()[0].supplied, supply);
        std::vector<const IncludedDspf*> of_inv = built->dspf->included_in(inv);
        ASSERT_EQ(of_inv.size(), 1u);
        EXPECT_TRUE(built->dspf->included_in(nullptr).empty());
        const IncludedDspf& dspf = *of_inv[0];
        ASSERT_EQ(dspf.blocks(), 2u);
        EXPECT_EQ(dspf.block(0).net.name, "A");
        EXPECT_EQ(dspf.block(1).net.name, "Y");
        EXPECT_EQ(dspf.resistors(), 5u);
        EXPECT_EQ(dspf.capacitors(), 3u);
        EXPECT_EQ(dspf.chars().divider, "/");
        EXPECT_EQ(names(dspf.nodes_of(0)), "A MN1:G MP1:G");
        std::uint32_t block = 9;
        EXPECT_TRUE(dspf.block_named("y", block));
        EXPECT_EQ(block, 1u);
        EXPECT_TRUE(dspf.first_block_of("mn1:d", block));
        EXPECT_EQ(block, 1u);
        // a capacitor's nodes are not nodes of its block; `A:1` only parasitic
        // lines name
        EXPECT_FALSE(dspf.first_block_of("VSS", block));
        EXPECT_FALSE(dspf.first_block_of("A:1", block));
        // the parser reads the parasitic lines only without the supply
        EXPECT_EQ(inv->body.elements.size(), supply ? 2u : 10u);
    }
}

TEST(DspfEngine, ParasiticLinesAreReadOnce) {
    auto built = build(kRepo + "/golden/cases/dspf_included/deck.sp", true);
    const SubcktDef* inv = def_named(built->netlist, "inv");
    const IncludedDspf& dspf = *built->dspf->included_in(inv)[0];
    ReadError error;
    const ParasiticLines* lines = built->dspf->parasitics(dspf.file(), error);
    ASSERT_NE(lines, nullptr) << error.text();
    EXPECT_EQ(lines, built->dspf->parasitics(dspf.file(), error));
    ASSERT_EQ(lines->lines.size(), 8u);
    auto named = [&](std::string_view name) {
        const IncludedDspf* in = nullptr;
        const ParasiticLine* line = nullptr;
        EXPECT_TRUE(built->dspf->parasitic_named(inv, name, in, line, error));
        return line;
    };
    const ParasiticLine* r2 = named("r2");
    ASSERT_NE(r2, nullptr);
    EXPECT_EQ(r2->line, 14u);
    EXPECT_EQ(r2->block, 0u);
    std::string statement;
    EXPECT_TRUE(read_statement(dspf.file(), *r2, statement, error));
    EXPECT_EQ(statement, "R2 A:1 MN1:G 5\n");
    EXPECT_EQ(lines->words(*r2).nodes[1], "MN1:G");
    const ParasiticLine* c3 = named("C3");
    ASSERT_NE(c3, nullptr);
    EXPECT_EQ(c3->letter, RcLetter::C);
    EXPECT_EQ(c3->block, 1u);
    EXPECT_EQ(named("rload"), nullptr);
}

// The name and nodes of a parasitic line are those of its first line, after
// its leading white space; its statement is read again with its `+` lines
TEST(DspfEngine, ParasiticWordsAreThoseOfTheFirstLine) {
    const TempFolder folder;
    folder.write("inv.dspf", "*|DSPF 1.0\n.SUBCKT inv A Y\n*|NET A 1e-15\n*|P (A I 0 0 0)\n"
                             " \tR1  A\tA:1 $ x\n+ 10\nC1 A:1 0 1f\n.ENDS\n");
    const std::string deck =
        folder.write("deck.sp", "* words\n.include 'inv.dspf'\nxi in out inv\n.end\n").string();
    auto built = build(deck, true);
    const SubcktDef* inv = def_named(built->netlist, "inv");
    const IncludedDspf* dspf = nullptr;
    const ParasiticLine* r1 = nullptr;
    ReadError error;
    ASSERT_TRUE(built->dspf->parasitic_named(inv, "r1", dspf, r1, error)) << error.text();
    ASSERT_NE(r1, nullptr);
    const ParasiticLines* lines = built->dspf->parasitics(dspf->file(), error);
    ASSERT_NE(lines, nullptr);
    std::string statement;
    EXPECT_TRUE(read_statement(dspf->file(), *r1, statement, error));
    EXPECT_EQ(statement, " \tR1  A\tA:1 $ x\n+ 10\n");
    EXPECT_EQ(r1->column, 2u);
    const RcWords words = lines->words(*r1);
    EXPECT_EQ(words.name, "R1");
    EXPECT_EQ(words.nodes[0], "A");
    EXPECT_EQ(words.nodes[1], "A:1");
    EXPECT_EQ(lines->words(lines->lines[1]).name, "C1");
}

TEST(DspfEngine, LogicalNetsJoinBlocksThroughConnect) {
    auto built = build(kRepo + "/scripts/hspice_kit/connect/connect_dspf/deck.sp", true);
    const SubcktDef* inv = def_named(built->netlist, "inv");
    const IncludedDspf* dspf = built->dspf->included_in(inv)[0];
    const ConnectJoins none;
    LogicalNet a = logical_net(dspf, none, "mn1:g");
    EXPECT_EQ(a.name, "A");
    EXPECT_EQ(a.block, 0u);
    EXPECT_EQ(names(a.nodes), "a mn1:g mp1:g");
    EXPECT_EQ(logical_net(dspf, none, "a:1").dspf, nullptr);

    // `.connect Y yy`: `yy` is read as the DSPF net `Y` (golden `connect_dspf`)
    std::vector<const Item<Connect>*> connects;
    for (const Item<Connect>& c : inv->body.connects) connects.push_back(&c);
    const ConnectJoins joins = join_nodes(connects, {"A", "Y", "VDD", "VSS"}, {"yy", "VSS"});
    LogicalNet yy = logical_net(dspf, joins, "yy");
    EXPECT_EQ(yy.name, "Y");
    EXPECT_EQ(yy.dspf, dspf);
    EXPECT_EQ(yy.block, 1u);
    EXPECT_TRUE(yy.more_blocks.empty());
    EXPECT_EQ(names(yy.connected), "y");
    EXPECT_EQ(physical_net(dspf, joins, "Y").block, 1u);
    EXPECT_EQ(physical_net(dspf, joins, "mn1:d").dspf, nullptr);
}

TEST(DspfEngine, ConnectJoinsTwoBlocksIntoOneNet) {
    TempFolder folder;
    std::ifstream golden(kRepo + "/golden/cases/dspf_included/deck.sp");
    std::string text((std::istreambuf_iterator<char>(golden)), std::istreambuf_iterator<char>());
    text.insert(text.find(".ENDS"), ".connect MN1:D MN1:G\n");
    auto built = build(folder.write("deck.sp", text).string(), true);
    const SubcktDef* inv = def_named(built->netlist, "inv");
    const IncludedDspf* dspf = built->dspf->included_in(inv)[0];
    std::vector<const Item<Connect>*> connects = {&inv->body.connects.at(0)};
    const ConnectJoins joins = join_nodes(connects, {}, {"MN1:D", "MN1:G"});
    // the first block in the file names the net, whichever node is asked
    for (const char* node : {"y", "a", "mp1:d"}) {
        LogicalNet net = logical_net(dspf, joins, node);
        EXPECT_EQ(net.name, "A") << node;
        EXPECT_EQ(net.block, 0u);
        EXPECT_EQ(net.more_blocks, std::vector<std::uint32_t>{1});
        EXPECT_EQ(names(net.connected), "mn1:d");
    }
    // two blocks that only share a node stay two nets
    EXPECT_EQ(logical_net(dspf, ConnectJoins{}, "y").name, "Y");
}

TEST(DspfEngine, PathsReadThroughTheFlattenedLevels) {
    TempFolder folder;
    auto built = build(flattened_deck(folder), true);
    const SubcktDef* top = def_named(built->netlist, "top");
    const IncludedDspf* dspf = built->dspf->included_in(top)[0];
    EXPECT_TRUE(dspf->flattens("xb0/"));
    EXPECT_EQ(built->dspf->flattening(top, "xb1/xi1/"), dspf);
    EXPECT_EQ(built->dspf->flattening(top, "xb7/"), nullptr);

    PathFinder literal(built->netlist, *built->top);
    PathFinder finder(built->netlist, *built->top, built->dspf.get());
    FoundPath found;
    PathError error;
    EXPECT_FALSE(literal.find(nullptr, "xtop.xb0.xi0.mn1", PathWant::Element, found, error));
    // the element letter in front: `MXB0/XI0/MN1`
    ASSERT_TRUE(finder.find(nullptr, "xtop.xb0.xi0.mn1", PathWant::Element, found, error));
    EXPECT_EQ(found.flat.kind, FlatReading::Kind::Element);
    EXPECT_EQ(found.flat.at, 5u);
    EXPECT_EQ(found.path, "xtop.mxb0/xi0/mn1");
    ASSERT_NE(found.element, nullptr);
    EXPECT_EQ(found.element->name(), "MXB0/XI0/MN1");

    // a level that the DSPF flattens names its nets
    ASSERT_TRUE(finder.find(nullptr, "xtop.xb0", PathWant::Instance, found, error));
    EXPECT_EQ(found.flat.kind, FlatReading::Kind::Names);
    EXPECT_EQ(found.flat.prefix, "xb0/");
    EXPECT_EQ(found.path, "xtop");
    EXPECT_FALSE(finder.find(nullptr, "xtop.xb3", PathWant::Instance, found, error));

    // a parasitic line, which the parser did not read
    ASSERT_TRUE(finder.find(nullptr, "xtop.r6", PathWant::Element, found, error));
    EXPECT_EQ(found.flat.kind, FlatReading::Kind::Parasitic);
    ASSERT_NE(found.parasitic, nullptr);
    EXPECT_EQ(found.parasitic->line, 23u);
    EXPECT_FALSE(finder.find(nullptr, "xtop.r6.x1", PathWant::Element, found, error));
    EXPECT_EQ(error.kind, PathError::Kind::ParasiticNotInstance);
    EXPECT_EQ(error.at, 5u);
    EXPECT_EQ(error.parasitic->line, 23u);
    EXPECT_FALSE(finder.find(nullptr, "xtop.r77", PathWant::Element, found, error));
    EXPECT_EQ(error.kind, PathError::Kind::NoSuchName);
    EXPECT_EQ(error.dspf, dspf);
}

TEST(DspfEngine, ParasiticLinesOfAChangedFileAreAnError) {
    TempFolder folder;
    auto built = build(flattened_deck(folder), true);
    folder.write("top.dspf", "*|DSPF 1.0\n");
    PathFinder finder(built->netlist, *built->top, built->dspf.get());
    FoundPath found;
    PathError error;
    EXPECT_FALSE(finder.find(nullptr, "xtop.r6", PathWant::Element, found, error));
    EXPECT_EQ(error.kind, PathError::Kind::DspfUnreadable);
    EXPECT_TRUE(error.changed);
}

TEST(DspfEngine, BackAnnotatedNamesBelowTheScope) {
    auto built = build(kRepo + "/scripts/hspice_kit/dspf_hier/hier_missing_instance/deck.sp");
    const std::vector<BackAnnotated>& files = built->dspf->back_annotated();
    ASSERT_EQ(files.size(), 1u);
    const BackAnnotated& dspf = files[0];
    ASSERT_EQ(dspf.status, BackAnnotated::Status::Read) << dspf.error.text();
    EXPECT_EQ(dspf.option.scope, "top");
    EXPECT_TRUE(dspf.rail);
    // `top` is read as the instance `xtop` (kit `dspf_hier`, `hier_scope_x_dropped`)
    EXPECT_EQ(dspf.target.kind, Target::Kind::Instance);
    EXPECT_EQ(dspf.target.path, "xtop");
    EXPECT_EQ(dspf.target.def, def_named(built->netlist, "top"));
    ASSERT_EQ(dspf.blocks.size(), 2u);
    EXPECT_EQ(dspf.fits[0].kind, BlockFit::Kind::Net);
    ASSERT_EQ(dspf.fits[1].kind, BlockFit::Kind::Below);
    EXPECT_EQ(dspf.below[dspf.fits[1].instance].path, "xb0");
    EXPECT_EQ(dspf.below[dspf.fits[1].instance].def, def_named(built->netlist, "buf"));
    EXPECT_TRUE(dspf.hierarchical);
    std::uint32_t block = 0;
    EXPECT_TRUE(dspf.block_of("XB0", "MID", block));
    EXPECT_EQ(block, 1u);
    EXPECT_TRUE(dspf.block_of("", "n1", block));
    EXPECT_EQ(block, 0u);
    EXPECT_FALSE(dspf.block_of("xb1", "mid", block));
    // `XB0/XI9/MN1` names no instance: its block is not expanded
    EXPECT_EQ(dspf.records, 6u);
    EXPECT_EQ(dspf.resolved, 5u);
    ASSERT_EQ(dspf.record_misses.size(), 1u);
    const RecordMiss& miss = dspf.record_misses[0];
    EXPECT_EQ(miss.kind, RecordMiss::Kind::InstanceMissing);
    EXPECT_EQ(miss.instance, "XB0/XI9/MN1");
    EXPECT_EQ(miss.miss.start, 4u);
    EXPECT_EQ(miss.miss.end, 7u);
    EXPECT_EQ(miss.miss.at, "xb0");
    EXPECT_EQ(miss.miss.def, def_named(built->netlist, "buf"));
    EXPECT_EQ(dspf.not_expanded, std::vector<std::uint32_t>{1});
}

TEST(DspfEngine, BackAnnotatedScopes) {
    auto built = build(kRepo + "/golden/cases/dspf_backannot/deck.sp");
    const BackAnnotated& dspf = built->dspf->back_annotated().at(0);
    ASSERT_EQ(dspf.status, BackAnnotated::Status::Read);
    EXPECT_EQ(dspf.target.kind, Target::Kind::Def);
    EXPECT_EQ(dspf.target.def, def_named(built->netlist, "inv"));
    EXPECT_EQ(dspf.fits[0].kind, BlockFit::Kind::Net);
    EXPECT_EQ(dspf.fits[1].kind, BlockFit::Kind::Net);
    EXPECT_EQ(dspf.records, 4u);
    EXPECT_EQ(dspf.resolved, 4u);

    TempFolder folder;
    folder.write("a.dspf", "*|DSPF 1.0\n*|NET zz 1e-15\n*|I (M1:Q M1 Q I 0 0 0)\n"
                           "R1 zz zz:1 1\n");
    auto other = build(folder
                           .write("deck.sp", "* scopes\n.option sim_dspf=\"@inv a.dspf\"\n"
                                             ".option sim_dspf=gone.dspf\n"
                                             ".option sim_dspf=a.dspf\nm1 d g 0 0 nch\n.end\n")
                           .string());
    const std::vector<BackAnnotated>& files = other->dspf->back_annotated();
    ASSERT_EQ(files.size(), 3u);
    EXPECT_EQ(files[0].status, BackAnnotated::Status::ScopeUnknown);
    EXPECT_EQ(files[1].status, BackAnnotated::Status::FileMissing);
    ASSERT_EQ(files[2].status, BackAnnotated::Status::Read);
    EXPECT_FALSE(files[2].rail);
    EXPECT_EQ(files[2].fits[0].kind, BlockFit::Kind::Unmatched);
    // a pin that names no terminal of the MOSFET only reports the fit
    ASSERT_EQ(files[2].record_misses.size(), 1u);
    EXPECT_EQ(files[2].record_misses[0].kind, RecordMiss::Kind::PinUnknown);
    EXPECT_TRUE(files[2].not_expanded.empty());
}

TEST(DspfEngine, DefaultTerminals) {
    std::size_t terminal = 0;
    EXPECT_TRUE(terminal_of(RecordKind::Mosfet, 'm', 4, "drain", terminal));
    EXPECT_EQ(terminal, 0u);
    EXPECT_FALSE(terminal_of(RecordKind::Mosfet, 'm', 4, "Q", terminal));
    EXPECT_TRUE(terminal_of(RecordKind::OtherElement, 'j', 3, "g", terminal));
    EXPECT_EQ(terminal_names(RecordKind::Bjt, 'q'), "C, B, E, S");
}
