#include "deck/file_stamp.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <system_error>
#include <tuple>

#ifdef _WIN32
#include <io.h>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace spice {

namespace fs = std::filesystem;

namespace {

// The longest tick: some disks tell the time in steps of two seconds. And the clock of another
// machine, which has the disk, can be a little behind the one here
constexpr std::int64_t kTick = 2'000'000'000;

std::int64_t now() {
    const auto since_1970 = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::nanoseconds>(since_1970).count();
}

#ifdef _WIN32

std::uint64_t whole(DWORD high, DWORD low) { return std::uint64_t{high} << 32 | low; }

// Windows counts steps of 100 ns since 1601
std::int64_t since_1970(LARGE_INTEGER time) { return (time.QuadPart - 116444736000000000) * 100; }

// What the system says of an open file
bool ask(std::FILE* file, FileStamp& stamp) {
    const auto open = reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(file)));
    BY_HANDLE_FILE_INFORMATION which;
    FILE_BASIC_INFO times;
    if (!GetFileInformationByHandle(open, &which) ||
        !GetFileInformationByHandleEx(open, FileBasicInfo, &times, sizeof times)) {
        return false;
    }
    stamp.number = whole(which.nFileIndexHigh, which.nFileIndexLow);
    stamp.size = whole(which.nFileSizeHigh, which.nFileSizeLow);
    stamp.date = since_1970(times.LastWriteTime);
    stamp.last_change = since_1970(times.ChangeTime);
    return true;
}

#else

std::int64_t since_1970(const timespec& time) {
    return std::int64_t{time.tv_sec} * 1'000'000'000 + time.tv_nsec;
}

// What the system says of an open file
bool ask(std::FILE* file, FileStamp& stamp) {
    struct stat told = {};
    if (::fstat(::fileno(file), &told) != 0) return false;
    stamp.number = told.st_ino;
    stamp.size = static_cast<std::uint64_t>(told.st_size);
#ifdef __APPLE__
    stamp.date = since_1970(told.st_mtimespec);
    stamp.last_change = since_1970(told.st_ctimespec);
#else
    stamp.date = since_1970(told.st_mtim);
    stamp.last_change = since_1970(told.st_ctim);
#endif
    return true;
}

#endif

} // namespace

// (The file is opened, as only this makes a disk in the network ask its server. Else it can tell
// what was so a minute ago)
FileStamp FileStamp::of(const std::string& path) {
    FileStamp stamp;
    std::error_code ignored;
    const fs::file_type type = fs::status(path, ignored).type();
    // (one that is missing both times was not written)
    stamp.is_certain = type == fs::file_type::not_found;
    // (who opens a pipe waits for the program that writes it)
    if (type != fs::file_type::regular) return stamp;
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) return stamp;
    const std::int64_t taken = now();
    stamp.is_there = ask(file, stamp);
    std::fclose(file);
    // (a date in the future was set by a program: it says nothing)
    const std::int64_t written = stamp.date > taken ? 0 : stamp.date;
    stamp.is_certain = stamp.is_there && taken - std::max(stamp.last_change, written) >= kTick;
    return stamp;
}

Changed FileStamp::changed(const FileStamp& now) const {
    const auto all = [](const FileStamp& of) {
        return std::tie(of.is_there, of.number, of.size, of.date, of.last_change);
    };
    return all(*this) != all(now) ? Changed::Yes : is_certain ? Changed::No : Changed::Maybe;
}

} // namespace spice
