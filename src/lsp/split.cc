// The files of a split, and its command line.
#include "lsp/split.h"

#include <cerrno>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <system_error>

#include "deck/paths.h"

namespace spice::lsp {

namespace {

namespace fs = std::filesystem;

// The limit of `netlist-lsp split` when no option gives one: 40 MiB, a fifth
// below the most that VS Code gives to an extension, for the lines that a
// user adds.
constexpr language::SplitSize kDefaultLimit = {std::size_t{40} << 20, SIZE_MAX};

constexpr const char* kUsage = "netlist-lsp split <file> [--bytes <n>] [--lines <n>] [--replace]";

// The files of `folder` that a split of the original `name` wrote
bool old_copy(const fs::path& folder, const std::string& name, std::vector<fs::path>& found,
              std::string& error) {
    std::error_code failed;
    for (fs::directory_iterator entry(folder, failed), end; !failed && entry != end;
         entry.increment(failed)) {
        if (language::is_split_file(name, entry->path().filename().string())) {
            found.push_back(entry->path());
        }
    }
    if (failed) error = folder.string() + ": " + system_error(failed.value());
    return !failed;
}

bool write_file(const fs::path& path, const std::string& text, std::string& error) {
    std::FILE* file = std::fopen(path.string().c_str(), "wb");
    bool written = file != nullptr && std::fwrite(text.data(), 1, text.size(), file) == text.size();
    if (file != nullptr && std::fclose(file) != 0) written = false;
    if (!written) error = path.string() + ": " + system_error(errno);
    return written;
}

// The file name of `path`
std::string name_of(const std::string& path) { return fs::path(path).filename().string(); }

// A number above 0, as an option gives it
bool count_of(const std::string& text, std::size_t& count) {
    const char* start = text.data() + (!text.empty() && text[0] == '+' ? 1 : 0);
    const char* end = text.data() + text.size();
    std::from_chars_result read = std::from_chars(start, end, count);
    return start != end && read.ec == std::errc() && read.ptr == end && count > 0;
}

} // namespace

bool split_file(const std::string& path, language::SplitSize limit, bool replace,
                SplitDone& done, std::string& error) {
    fs::path file(path);
    std::string name = file.filename().string();
    if (name.empty() || name == "." || name == "..") {
        error = path + ": not the name of a file";
        return false;
    }
    fs::path folder = file.parent_path().empty() ? fs::path(".") : file.parent_path();
    std::string text;
    if (!read_file(path, text, error)) {
        error = path + ": " + error;
        return false;
    }
    language::SplitPlan split = language::split_plan(path, name, text, limit);
    if (!split.error.empty()) {
        error = split.error;
        return false;
    }
    std::vector<fs::path> old;
    if (!old_copy(folder, name, old, error)) return false;
    done.top = (folder / split.files[0].name).string();
    if (!old.empty() && !replace) {
        error = done.top + " is there already (`--replace` writes it again)";
        return false;
    }
    for (const fs::path& written : old) {
        std::error_code failed;
        if (!fs::remove(written, failed) && failed) {
            error = written.string() + ": " + system_error(failed.value());
            return false;
        }
    }
    // the file that includes the parts is written when they are all there
    for (auto part = split.files.rbegin(); part != split.files.rend(); ++part) {
        if (!write_file(folder / part->name, part->text, error)) return false;
    }
    done.parts = split.files.size() - 1;
    for (const language::SplitLong& piece : split.long_pieces) {
        done.long_pieces.push_back({split.files[piece.file].name, piece.line, piece.size});
    }
    return true;
}

bool split_command(const std::vector<std::string>& args, std::string& out) {
    std::string file;
    language::SplitSize limit = kDefaultLimit;
    bool replace = false;
    for (std::size_t k = 0; k < args.size(); ++k) {
        const std::string& arg = args[k];
        if (arg == "--bytes" || arg == "--lines") {
            std::size_t count = 0;
            if (k + 1 == args.size() || !count_of(args[k + 1], count)) {
                out = arg + " needs a number above 0\n" + kUsage;
                return false;
            }
            (arg == "--bytes" ? limit.bytes : limit.lines) = count;
            ++k;
        } else if (arg == "--replace") {
            replace = true;
        } else if (file.empty() && arg.rfind("--", 0) != 0) {
            file = arg;
        } else {
            out = arg + ": not understood\n" + kUsage;
            return false;
        }
    }
    if (file.empty()) {
        out = kUsage;
        return false;
    }
    SplitDone done;
    if (!split_file(file, limit, replace, done, out)) return false;
    out = done.top + "\n" + std::to_string(done.parts) + " parts beside " + name_of(file) +
          ", which is not changed; " + name_of(done.top) + " includes them.\n";
    for (const LongPiece& piece : done.long_pieces) {
        out += piece.file + " is longer than the limit: line " + std::to_string(piece.line) +
               " of " + name_of(file) + " starts " + std::to_string(piece.size.bytes) +
               " bytes that cannot be split.\n";
    }
    return true;
}

} // namespace spice::lsp
