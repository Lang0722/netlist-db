#include "deck/paths.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <system_error>

#include "text/chars.h"

namespace spice {

namespace fs = std::filesystem;

std::string folder_of(const std::string& path) { return fs::path(path).parent_path().string(); }

std::string_view file_name(std::string_view path) {
    const std::size_t slash = path.find_last_of("/\\");
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

std::string file_name_lowercase(const std::string& path) {
    std::string name = fs::path(path).filename().string();
    if (name == "." || name == "..") return "";
    return ascii_lower(name);
}

bool file_exists(const std::string& path) {
    std::error_code ignored;
    return fs::exists(path, ignored);
}

std::string join_path(const std::string& folder, const std::string& name) {
    return (fs::path(folder) / name).string();
}

std::string name_in(const std::string& folder, const std::string& file_name) {
    if (file_name.find('\\') == std::string::npos) return file_name;
    if (file_exists(join_path(folder, file_name))) return file_name;
    std::string with_slashes = file_name;
    std::replace(with_slashes.begin(), with_slashes.end(), '\\', '/');
    return file_exists(join_path(folder, with_slashes)) ? with_slashes : file_name;
}

IncludePath include_path(const std::vector<std::string>& roots, const std::string& folder,
                         const std::string& file_name) {
    IncludePath in_folder;
    in_folder.name = name_in(folder, file_name);
    in_folder.path = join_path(folder, in_folder.name);
    if (file_exists(in_folder.path) || fs::path(file_name).is_absolute()) return in_folder;
    for (const std::string& root : roots) {
        IncludePath in_root;
        in_root.in_including_folder = false;
        in_root.path = join_path(root, name_in(root, file_name));
        if (file_exists(in_root.path)) return in_root;
    }
    return in_folder;
}

std::string canonical_path(const std::string& path) {
    fs::path spelled(path);
    fs::path folder = spelled.parent_path();
    std::error_code not_found;
    fs::path real_folder = fs::canonical(folder.empty() ? fs::path(".") : folder, not_found);
    if (not_found) return "";
    return (real_folder / spelled.filename()).string();
}

std::string system_error(int code) {
    return std::string(std::strerror(code)) + " (os error " + std::to_string(code) + ")";
}

bool is_regular_file(const std::string& path, std::string& error) {
    std::error_code status_error;
    bool regular = fs::is_regular_file(path, status_error);
    if (status_error) {
        error = system_error(status_error.value());
        return false;
    }
    if (!regular) error = "not a regular file";
    return regular;
}

bool read_file(const std::string& path, std::string& bytes, std::string& error) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        error = system_error(errno);
        return false;
    }
    // The size of the file is only a hint: the loop reads to its end.
    std::error_code size_error;
    std::uintmax_t size = fs::file_size(path, size_error);
    bytes.clear();
    constexpr std::size_t kReadChunk = 64 * 1024;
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
    if (failed) error = system_error(errno);
    std::fclose(file);
    return !failed;
}

} // namespace spice
