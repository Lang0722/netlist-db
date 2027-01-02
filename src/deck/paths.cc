#include "deck/paths.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <system_error>
#include <utility>

#include "text/chars.h"

namespace spice {

namespace fs = std::filesystem;

std::string folder_of(const std::string& path) { return fs::path(path).parent_path().string(); }

std::string_view file_name(std::string_view path) {
    const std::size_t slash = path.find_last_of("/\\");
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

std::string join_path(const std::string& folder, const std::string& name) {
    return (fs::path(folder) / name).string();
}

bool file_exists(const std::string& path) {
    std::error_code ignored;
    return fs::exists(path, ignored);
}

namespace {

// A Windows path (`.\models\nmos.sp`) not found as written is also tried with
// `/`
std::string name_in(const std::string& folder, const std::string& file_name,
                    const HasFile& has_file) {
    if (file_name.find('\\') == std::string::npos) return file_name;
    if (has_file(join_path(folder, file_name))) return file_name;
    std::string with_slashes = file_name;
    std::replace(with_slashes.begin(), with_slashes.end(), '\\', '/');
    return has_file(join_path(folder, with_slashes)) ? with_slashes : file_name;
}

} // namespace

bool find_include(const std::vector<std::string>& roots, const std::string& folder,
                  const std::string& file_name, IncludePath& where, const HasFile& has_file) {
    where.name = name_in(folder, file_name, has_file);
    where.path = join_path(folder, where.name);
    where.in_including_folder = true;
    if (has_file(where.path)) return true;
    if (fs::path(file_name).is_absolute()) return false;
    return std::any_of(roots.begin(), roots.end(), [&](const std::string& root) {
        return find_in_folder(root, file_name, where, has_file);
    });
}

bool find_in_folder(const std::string& folder, const std::string& file_name, IncludePath& where,
                    const HasFile& has_file) {
    std::string path = join_path(folder, name_in(folder, file_name, has_file));
    if (!has_file(path)) return false;
    where.path = std::move(path);
    where.in_including_folder = false;
    return true;
}

std::string real_path(const std::string& path) {
    std::error_code error;
    fs::path found = fs::canonical(path, error);
    return error ? path : found.string();
}

std::string one_spelling(const std::string& path) {
    std::error_code error;
    fs::path found = fs::absolute(path, error); // (one that is not there would stay relative)
    if (!error) found = fs::weakly_canonical(found, error);
    return error ? path : found.string();
}

std::string FileNames::of(const std::string& path) {
    const fs::path spelled(path);
    const std::string folder = spelled.parent_path().string();
    std::unique_lock<std::mutex> lock(mutex_);
    auto known = folders_.find(folder);
    if (known == folders_.end()) {
        lock.unlock(); // (the disk can be slow)
        std::string one = one_spelling(folder.empty() ? "." : folder);
        lock.lock();
        known = folders_.emplace(folder, std::move(one)).first;
    }
    return (fs::path(known->second) / spelled.filename()).string();
}

std::string last_error() { return std::generic_category().message(errno); }

bool is_regular_file(const std::string& path, std::string& error) {
    std::error_code status_error;
    bool regular = fs::is_regular_file(path, status_error);
    if (status_error) {
        error = status_error.message();
        return false;
    }
    if (!regular) error = "not a regular file";
    return regular;
}

bool read_file(const std::string& path, std::string& bytes, std::string& error) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        error = last_error();
        return false;
    }
    // The size of the file is only a hint: the loop reads to its end.
    std::error_code size_error;
    std::uintmax_t size = fs::file_size(path, size_error);
    bytes.clear();
    constexpr std::size_t kReadChunk = std::size_t{64} * 1024;
    std::size_t chunk = size_error ? kReadChunk : static_cast<std::size_t>(size) + 1;
    for (;;) {
        std::size_t old_size = bytes.size();
        bytes.resize(old_size + chunk);
        std::size_t got = std::fread(&bytes[old_size], 1, chunk, file);
        bytes.resize(old_size + got);
        if (got < chunk) break;
        chunk = kReadChunk;
    }
    bool failed = std::ferror(file) != 0;
    if (failed) error = last_error();
    std::fclose(file);
    return !failed;
}

} // namespace spice
