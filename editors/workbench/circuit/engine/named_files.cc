#include "named_files.h"

#include <algorithm>
#include <filesystem>

#include "deck/paths.h"
#include "scan/lines.h"
#include "text/chars.h"

namespace view {

using namespace spice;
using std::size_t;
using std::string;
using std::string_view;

namespace {

bool is_word(char c) { return is_ascii_letter(c) || is_ascii_digit(c) || c == '_' || c == '$'; }

// Does the last word of this text stand before the name of a file? `tstonefile`, `rlgcfile`, `pwlfile`, `pwl file`, `sim_dspf`
bool names_file(string_view text) {
    text = trim_end(text);
    size_t at = text.size();
    while (at > 0 && is_word(text[at - 1])) --at;
    const string word = ascii_lower(text.substr(at));
    return (word.size() >= 4 && word.compare(word.size() - 4, 4, "file") == 0) || is_one_of(word, {"sim_dspf", "sim_spef", "sim_dspf_active", "sim_spef_active"});
}

} // namespace

string_view name_behind(string_view text) {
    text = trim(text);
    if (text.empty()) return text;
    if (text[0] == '\'' || text[0] == '"') return text.substr(1, std::min(text.find(text[0], 1), text.size()) - 1);
    return text.substr(0, text.find_first_of(" \t\r\n"));
}

bool is_there(const string& path) {
    std::error_code none;
    return std::filesystem::exists(path, none);
}

bool is_full_path(string_view path) { return !path.empty() && (path[0] == '/' || path[0] == '$' || path[0] == '~'); }

void NamedFiles::complete(string& text, size_t from, string_view known, const string& folder) {
    bool is_module = false; // an `.hdl` whose name has not come yet
    bool goes_on = false; // the line before ends with a `\`: this one is a part of it, and blank in `known`
    size_t behind = 0; // how many bytes come after this line: they stay
    for (size_t at = from, same = 0; at < text.size(); at = text.size() - behind + 1, same = known.find('\n', same) + 1) {
        behind = text.size() - std::min(text.find('\n', at), text.size());
        LineKind kind = line_kind(known.substr(same));
        if (goes_on && kind == LineKind::Blank) kind = LineKind::Plus;
        const string_view line = trim_end(string_view(text).substr(at, text.size() - behind - at));
        goes_on = !line.empty() && line.back() == '\\';
        if (kind != LineKind::Statement && kind != LineKind::Plus) continue;
        const size_t word = text.find_first_not_of(" \t", at);
        if (kind == LineKind::Statement) is_module = starts_with_ignore_case(string_view(text).substr(word), ".hdl");
        if (is_module) is_module = !complete_name(text, word + (kind == LineKind::Statement ? 4 : text[word] == '+'), text.size() - behind, folder, true);
        else for (size_t is = text.find('=', at); is < text.size() - behind; is = text.find('=', is + 1)) {
            const string_view before = string_view(text).substr(at, is - at);
            if (!names_file(before)) continue;
            Quotes quotes;
            if (dollar_comment(before, quotes) != kNotFound) break;
            complete_name(text, is + 1, text.size() - behind, folder, false);
        }
    }
}

// The name behind the byte `at`, in the line that ends at `end`. false: there is none
bool NamedFiles::complete_name(string& text, size_t at, size_t end, const string& folder, bool is_module) {
    string_view name = name_behind(string_view(text).substr(at, end - at));
    if (name.empty() || name == "\\") return false;
    const char before = name.data()[-1];
    string full = find(folder, string(name), is_module);
    if (const size_t blank = name.find_last_of(" \t"); full.empty() && blank != string_view::npos) {
        // `sim_dspf='xamp amp.spf'`: this file is for one cell
        if (full = find(folder, string(name.substr(blank + 1)), false); full.empty()) return missing_.emplace(name), true;
        name = name.substr(blank + 1);
    }
    if (full.empty()) {
        if (!is_module && before != '\'' && before != '"') return true; // (a word without quotes can be a parameter)
        full = is_full_path(name) ? string(name) : join_path(folder, string(name));
        missing_.insert(full);
    }
    if (is_module) add_modules(full);
    text.replace(static_cast<size_t>(name.data() - text.data()), name.size(), full);
    return true;
}

// It is beside the file that names it, or where the simulator runs. "": it is not there
string NamedFiles::find(const string& folder, const string& name, bool is_module) const {
    for (const string& one : {folder, home_}) {
        const string path = join_path(one, name);
        if (is_there(path)) return usual_(path);
        if (is_module && is_there(path + ".va")) return usual_(path + ".va");
    }
    return "";
}

void NamedFiles::add_modules(const string& path) {
    string text, error;
    if (!is_regular_file(path, error) || !read_file(path, text, error)) return;
    for (size_t at = text.find("module"); at != string::npos; at = text.find("module", at + 6)) {
        if (at > 0 && is_word(text[at - 1])) continue; // (`endmodule`)
        const size_t start = text.find_first_not_of(" \t\r\n", at + 6), end = std::min(text.find_first_of(" \t\r\n(;", start), text.size());
        if (start != string::npos && start > at + 6) modules_.insert(ascii_lower(string_view(text).substr(start, end - start)));
    }
}

} // namespace view
