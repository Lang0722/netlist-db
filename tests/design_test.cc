// A Design owns the deck, the netlist and the circuit of some files (spice/design.h).
#include "spice/design.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "temp_folder.h"

using namespace spice;

namespace {

const char* const kDeck = "* a divider\n"
                          ".param r=1k\n"
                          ".subckt half in out\nR1 in out r\nR2 out 0 r\n.ends\n"
                          "V1 a 0 2\nX1 a b half\n";

} // namespace

TEST(Design, HasTheThreeStages) {
    TempFolder folder;
    const Design design({folder.write("deck.sp", kDeck).string()});
    EXPECT_EQ(design.deck.files.size(), 1u);
    EXPECT_FALSE(design.netlist.has_errors);
    EXPECT_TRUE(design.has_circuit);
    EXPECT_EQ(design.circuit.count(&Cell::resistors), 2u);
    EXPECT_EQ(design.circuit.errors, 0u);
}

TEST(Design, StaysWhereItIsWhenItsOwnerMoves) {
    TempFolder folder;
    auto read = std::make_unique<Design>(
        std::vector<std::string>{folder.write("deck.sp", kDeck).string()});
    const std::unique_ptr<Design> design = std::move(read);
    EXPECT_EQ(design->circuit.models.size(), 0u);
    EXPECT_EQ(design->circuit.cells.back().voltage_sources.front().name(), "V1");
}

TEST(Design, OfOneSubckt) {
    TempFolder folder;
    const std::vector<std::string> paths = {folder.write("deck.sp", kDeck).string()};
    ElabOptions options;
    options.subckt = "half";
    EXPECT_EQ(Design(paths, ParseOptions(), options).circuit.device_count(), 2u);
    options.subckt = "other";
    EXPECT_FALSE(Design(paths, ParseOptions(), options).has_circuit);
}
