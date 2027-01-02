#include "view/own_file.h"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string_view>

#include "deck/paths.h"
#include "text/digest.h"

namespace spice::view {

using std::size_t;
using std::string;
using std::string_view;

namespace {

constexpr string_view kHeader = "* Written by netlist-db ("; // the digest, and `)`
// of files that are older than this program is
constexpr string_view kOldHeader = "* Written by the Circuit Workbench (";
constexpr size_t kDigits = 16;

string digest_of(string_view text) {
    Digest digest;
    digest.add(text);
    char hex[kDigits + 1];
    std::snprintf(hex, sizeof hex, "%016llx",
                  static_cast<unsigned long long>(digest.value().first));
    return hex;
}

} // namespace

bool is_own_file(const string& path) {
    string bytes, error;
    if (!is_regular_file(path, error) || !read_file(path, bytes, error)) return false;
    for (const string_view header : {kHeader, kOldHeader}) {
        const size_t from = header.size(), to = from + kDigits;
        if (bytes.size() > to && bytes.compare(0, from, header) == 0 && bytes[to] == ')') {
            return bytes.compare(from, kDigits, digest_of(string_view(bytes).substr(to + 1))) == 0;
        }
    }
    return false;
}

string write_own_file(const string& path, const string& about, const string& text) {
    namespace fs = std::filesystem;
    std::error_code failed;
    const string file = fs::exists(path, failed) ? fs::canonical(path, failed).string()
                                                 : path; // (a link stays one)
    // (where that fails, the file cannot be written either)
    fs::create_directories(fs::path(file).parent_path(), failed);
    // (a name of its own, for two programs that write the same file)
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    const string all = ": " + about + "\n\n" + text,
                 part = file + "." + std::to_string(now) + ".part";
    std::ofstream to(part, std::ios::binary);
    to << kHeader << digest_of(all) << ')' << all;
    to.close();
    if (!to) {
        failed.assign(errno, std::generic_category());
    } else {
        fs::rename(part, file, failed);
    }
    if (!failed) return "";
    const string why = failed.message();
    fs::remove(part, failed);
    return why;
}

} // namespace spice::view
