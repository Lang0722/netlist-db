// The rule that tells whether a file is still the one that was read: each way to change a file is
// seen, also one that keeps its size and its date
#include "deck/file_stamp.h"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <string>
#include <thread>

#include "temp_folder.h"

namespace {

namespace fs = std::filesystem;
using spice::Changed;
using spice::FileStamp;
using std::string;

// Until a file that was written just now is no new one any more
void wait_for_certain(const string& path) {
    while (!FileStamp::of(path).is_certain)
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
}

} // namespace

TEST(FileStamp, SeesEachChange) {
    const TempFolder folder;
    const string path = folder.write("a.sp", "r1 a b 10\n").string();
    FileStamp was = FileStamp::of(path);
    EXPECT_TRUE(was.is_there);
    EXPECT_EQ(was.size, 10u);
    const auto changed = [&] {
        const FileStamp now = FileStamp::of(path);
        const bool is_changed = was.changed(now) == Changed::Yes;
        was = now;
        return is_changed;
    };
    EXPECT_FALSE(changed());
    folder.write("a.sp", "r1 a b 100\n"); // another size
    EXPECT_TRUE(changed());

    // the same size and the same date: another file in its place
    const fs::file_time_type date = fs::last_write_time(path);
    const string other = folder.write("b.sp", "r1 a b 200\n").string();
    fs::last_write_time(other, date);
    fs::rename(other, path);
    EXPECT_EQ(fs::last_write_time(path), date);
    EXPECT_TRUE(changed());

    fs::remove(path);
    EXPECT_TRUE(changed());
    EXPECT_FALSE(was.is_there);
    EXPECT_FALSE(changed());
    folder.write("a.sp", "r1 a b 200\n");
    EXPECT_TRUE(changed());
}

// A file that was written just now can be written once more in the same tick of the clock: its
// stamp proves nothing. After a while it does, also when a program has set the date of the file to
// now
TEST(FileStamp, ProvesNothingOfANewFile) {
    const TempFolder folder;
    const string path = folder.write("a.sp", "r1 a b 10\n").string();
    fs::last_write_time(path, fs::file_time_type::clock::now() - std::chrono::hours(1));
    const FileStamp soon = FileStamp::of(path);
    EXPECT_EQ(soon.changed(FileStamp::of(path)), Changed::Maybe);

    const auto start = std::chrono::steady_clock::now();
    wait_for_certain(path);
    EXPECT_GE(std::chrono::steady_clock::now() - start, std::chrono::milliseconds(1500));
    const FileStamp later = FileStamp::of(path);
    EXPECT_EQ(later.changed(FileStamp::of(path)), Changed::No);
    EXPECT_EQ(soon.changed(later), Changed::Maybe); // (it did not prove anything then)

    // the same size and the same date
    const fs::file_time_type date = fs::last_write_time(path);
    folder.write("a.sp", "r1 a b 20\n");
    fs::last_write_time(path, date);
    EXPECT_EQ(later.changed(FileStamp::of(path)), Changed::Yes);
}

// One that is missing is not read, and a missing one stays so; what is no file is always read again
TEST(FileStamp, OfWhatIsNoFile) {
    const TempFolder folder;
    const FileStamp missing = FileStamp::of(folder.file("none.sp"));
    EXPECT_FALSE(missing.is_there);
    EXPECT_EQ(missing.changed(FileStamp::of(folder.file("none.sp"))), Changed::No);
    folder.write("none.sp", "r1 a b 10\n");
    EXPECT_EQ(missing.changed(FileStamp::of(folder.file("none.sp"))), Changed::Yes);
    const FileStamp is_folder = FileStamp::of(folder.path().string());
    EXPECT_FALSE(is_folder.is_there);
    EXPECT_EQ(is_folder.changed(FileStamp::of(folder.path().string())), Changed::Maybe);
    EXPECT_EQ(FileStamp().changed(FileStamp()), Changed::Maybe);
}
