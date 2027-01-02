// The files that simulations have left beside a netlist (view/result_files.h).
#include "view/result_files.h"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#include "temp_folder.h"

namespace fs = std::filesystem;
using spice::view::result_files;
using spice::view::ResultFiles;
using spice::view::ResultRuns;
using std::string;
using Texts = std::vector<string>;

namespace {

// A folder whose files were written so many seconds ago
class Folder {
  public:
    void write(const string& name, int seconds, std::size_t bytes = 1) const {
        folder_.write(name, string(bytes, 'x'));
        age(name, seconds);
    }
    void age(const string& name, int seconds) const {
        fs::last_write_time(folder_.path() / name,
                            fs::file_time_type::clock::now() - std::chrono::seconds(seconds));
    }
    string at(const string& name) const { return folder_.file(name); }

  private:
    TempFolder folder_;
};

// `from..to count size old`, of each
Texts texts_of(const std::vector<ResultRuns>& all) {
    Texts texts;
    for (const ResultRuns& one : all) {
        texts.push_back(one.from + ".." + one.to + " " + std::to_string(one.count) + " " +
                        std::to_string(one.size) + (one.is_old ? " old" : ""));
    }
    return texts;
}

} // namespace

TEST(ViewResultFiles, TheyHaveTheNameOfTheNetlistAndAreOldWhenAnyFileOfItWasChangedAfterThem) {
    const Folder folder;
    folder.write("ldo.sp", 600);
    folder.write("load.inc", 100);
    folder.write("ldo.tr0", 50, 2500);
    folder.write("LDO.mt0", 60);
    folder.write("ldo.sp.ac0", 300);
    for (const char* other : {"ldo.lis", "ldo.trace", "ota.sp", "ota.raw", "ldo2.tr0"}) {
        folder.write(other, 50);
    }
    const string deck = folder.at("ldo.sp");
    const ResultFiles found = result_files(deck, {deck, folder.at("load.inc")});
    EXPECT_EQ(texts_of(found.own), (Texts{"ldo.tr0..ldo.tr0 1 2500", "LDO.mt0..LDO.mt0 1 1",
                                          "ldo.sp.ac0..ldo.sp.ac0 1 1 old"}));
    EXPECT_EQ(texts_of(found.others), (Texts{"ldo2.tr0..ldo2.tr0 1 0", "ota.raw..ota.raw 1 0"}));
    EXPECT_EQ(found.more, 0u);
    // (without the file that it includes the netlist is older. A clock that is
    // off by a second does not count)
    const auto old = [&] {
        Texts names;
        for (const ResultRuns& one : result_files(deck, {deck}).own) {
            if (one.is_old) names.push_back(one.from);
        }
        return names;
    };
    EXPECT_EQ(old(), Texts{});
    folder.age("ldo.sp", 49);
    EXPECT_EQ(old(), (Texts{"LDO.mt0", "ldo.sp.ac0"}));
    EXPECT_FALSE(spice::view::is_outdated(folder.at("ldo.tr0"), {deck}));
    EXPECT_TRUE(spice::view::is_outdated(folder.at("LDO.mt0"), {deck}));

    const ResultFiles none = result_files(folder.at("gone/a.sp"), {deck});
    EXPECT_TRUE(none.own.empty() && none.others.empty() && none.more == 0);
}

TEST(ViewResultFiles, TheRunsOfOneSimulationGoTogetherAndWhatIsLeftOutIsCounted) {
    const Folder folder;
    const auto write_runs = [&](const string& name, std::size_t n, int seconds) {
        for (std::size_t k = 0; k < n; ++k) folder.write(name + std::to_string(k), seconds, 10 + k);
    };
    folder.write("ldo.sp", 100);
    write_runs("ldo.tr", 30, 60);
    write_runs("ldo.mt", 30, 200);
    folder.write("ldo.mt3", 40, 500); // (one run was made again)
    write_runs("tb_a.tr", 12, 50);
    for (int k = 0; k < 24; ++k) folder.write("x" + std::to_string(k) + ".raw", 50);
    const string deck = folder.at("ldo.sp");
    const ResultFiles found = result_files(deck, {deck});
    EXPECT_EQ(texts_of(found.own), (Texts{"ldo.mt3..ldo.mt3 1 500", "ldo.tr0..ldo.tr29 30 39",
                                          "ldo.mt0..ldo.mt29 29 39 old"}));
    ASSERT_EQ(found.others.size(), 20u);
    EXPECT_EQ(texts_of(found.others)[0], "tb_a.tr0..tb_a.tr11 12 0");
    EXPECT_EQ(found.more, 5u);
}

TEST(ViewResultFiles, TheListingsOfANetlist) {
    const Folder folder;
    const string deck = folder.at("ldo.sp");
    EXPECT_EQ(spice::view::listings_of(deck), Texts{});
    folder.write("ldo.sp.lis", 5);
    EXPECT_EQ(spice::view::listings_of(deck), Texts{folder.at("ldo.sp.lis")});
    folder.write("ldo.lis", 5);
    EXPECT_EQ(spice::view::listings_of(deck),
              (Texts{folder.at("ldo.lis"), folder.at("ldo.sp.lis")}));
}
