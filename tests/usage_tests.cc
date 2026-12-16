// Tests of the count of MOSFETs by model (`model_usage`): it reads an
// instance once and keeps its counts, and its counts are the tally of the
// rows of `for_each_mosfet_model`, which reads every instance.
// (`tests/fuzz.py usage` compares the two on random netlists.)
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <string>

#include "check.h"
#include "spice/models.h"
#include "spice/netlist.h"
#include "spice/parser.h"

using namespace spice;

namespace {

namespace fs = std::filesystem;

// A netlist. (It points into the deck.)
struct Built {
    Deck deck;
    Netlist netlist;
};

// The netlist `text` (a title line is added)
std::unique_ptr<Built> build(const std::string& text) {
    fs::path file = fs::temp_directory_path() / "spice_usage_tests.sp";
    std::ofstream(file, std::ios::binary) << "* test\n" << text;
    auto built = std::make_unique<Built>();
    built->deck = parse_deck({file.string()});
    built->netlist = build_netlist(built->deck);
    fs::remove(file);
    return built;
}

// How many rows have each model, or each error message
using Tally = std::map<std::string, std::uint64_t>;

Tally listed(const Netlist& netlist) {
    Tally tally;
    for_each_mosfet_model(netlist, "", [&](const MosfetRow& row) {
        tally[row.ok ? std::string(row.selection.model_name()) : row.error.message()] += 1;
    });
    return tally;
}

Tally counted(const Netlist& netlist) {
    ModelUsage usage;
    CHECK(model_usage(netlist, "", usage));
    Tally tally;
    for (const ModelUsage::Use& use : usage.models) {
        tally[std::string(use.model->text((*use.model)->name))] += use.mosfets;
    }
    for (const ModelUsage::Failure& failure : usage.errors) {
        tally[failure.error.message()] += failure.count;
    }
    return tally;
}

void test_count_is_the_tally_of_the_list() {
    auto built = build(".option parhier=local\n"
                       ".param top=1u\n"
                       ".model n.1 nmos lmin=0 lmax=1u wmin=0 wmax=1\n"
                       ".model n.2 nmos lmin=1u lmax=1 wmin=0 wmax=1\n"
                       ".model p pmos\n"
                       ".subckt leaf d g l=0.5u\n"
                       "M1 d g 0 0 n l=l w=1u\n"
                       "M2 d g 0 0 p l=top w=1u\n"
                       "M3 d g 0 0 nomodel l=l w=1u\n"
                       ".ends\n"
                       ".subckt row d g len=0.5u\n"
                       "X1 d g leaf l=len\n"
                       "X2 d g leaf l='len*4'\n"
                       "X3 d g leaf\n"
                       "X4 d g nosub\n"
                       ".ends\n"
                       "X1 d g row\n"
                       "X2 d g row len=2u\n"
                       "X3 d g row len=2u\n"
                       "X4 d g row\n");
    Tally list = listed(built->netlist);
    CHECK(list["n.1"] == 6);
    CHECK(list["n.2"] == 6);
    CHECK(list["p"] == 12);
    CHECK(counted(built->netlist) == list);
}

// 40 levels, each with two instances of the one below: 2^40 MOSFETs
void test_instances_that_repeat_are_read_once() {
    std::string text = ".model n nmos\n"
                       ".subckt s0 d\n"
                       "M1 d d 0 0 n l=1u w=1u\n"
                       ".ends\n";
    for (int k = 1; k <= 40; ++k) {
        std::string below = "s" + std::to_string(k - 1);
        text += ".subckt s" + std::to_string(k) + " d\nX1 d " + below + "\nX2 d " + below +
                "\n.ends\n";
    }
    text += "X1 d s40\n";
    auto built = build(text);
    ModelUsage usage;
    CHECK(model_usage(built->netlist, "", usage));
    CHECK(usage.mosfets == std::uint64_t{1} << 40);
    CHECK(usage.models.size() == 1 && usage.models[0].mosfets == usage.mosfets);
    CHECK(usage.errors.empty());
    // (the MOSFET reads nothing from above: no read is too far)
    CHECK(usage.far_reads.empty());
}

// The condition of an `.if` line compares exactly, and an expression does
// not: `p` is 0 as a value in X1 and in X2, and true as a condition in X2.
void test_condition_reads_its_own_value() {
    auto built = build(".option parhier=local\n"
                       ".model n nmos\n"
                       ".subckt leaf d\n"
                       ".if (p)\n"
                       "M1 d d 0 0 n l=1u w=1u\n"
                       ".endif\n"
                       ".ends\n"
                       ".subckt mid d a=1 b=1\n"
                       ".param p='a>b'\n"
                       "X1 d leaf\n"
                       ".ends\n"
                       "X1 d mid a=1 b=1.0000000000001\n"
                       "X2 d mid a=1.0000000000001 b=1\n"
                       "X3 d mid a=2 b=1\n");
    Tally list = listed(built->netlist);
    CHECK(list["n"] == 2);
    CHECK(counted(built->netlist) == list);
}

// A read from more levels above than HSPICE reads is named, also where the
// counts of the instances come from the memo.
void test_far_reads_are_named() {
    std::string text = ".param far=1u\n"
                       ".model n nmos\n"
                       ".subckt s0 d\n"
                       "M1 d d 0 0 n l=far w=1u\n"
                       ".ends\n";
    for (int k = 1; k <= 40; ++k) {
        std::string below = "s" + std::to_string(k - 1);
        text += ".subckt s" + std::to_string(k) + " d\nX1 d " + below + "\nX2 d s0\n.ends\n";
    }
    text += "X1 d s40\nX2 d s40\n";
    auto built = build(text);
    ModelUsage usage;
    CHECK(model_usage(built->netlist, "", usage));
    CHECK(usage.mosfets == 2 * 41);
    CHECK(usage.far_reads.size() == 1 && usage.far_reads[0].name == "far");
    CHECK(counted(built->netlist) == listed(built->netlist));
}

} // namespace

int main() {
    test_count_is_the_tally_of_the_list();
    test_instances_that_repeat_are_read_once();
    test_condition_reads_its_own_value();
    test_far_reads_are_named();
    return test_result("usage tests");
}
