#include "view/named_files.h"

#include <algorithm>
#include <filesystem>

#include "deck/paths.h"
#include "scan/lines.h"
#include "text/chars.h"

namespace spice::view {

using std::size_t;
using std::string;
using std::string_view;

namespace {

bool is_word(char c) { return is_ascii_letter(c) || is_ascii_digit(c) || c == '_' || c == '$'; }

// The first line of `text`, which begins behind it then. (A CR alone ends one, too, and the parser
// has a line break for it)
string_view take(string_view& text) {
    const size_t end = std::min(text.find_first_of("\r\n"), text.size());
    const string_view line = text.substr(0, end);
    text.remove_prefix(std::min(end + (text.substr(end, 2) == "\r\n" ? 2 : 1), text.size()));
    return line;
}

} // namespace

struct NamedFiles::Name {
    string_view text;
    bool is_quoted;
};
enum class NamedFiles::Kind { None, Module, File, Perhaps };

// What the last word before a `=` says of the value. A person can have a parameter `profile`, or a
// cell of theirs a parameter `file`: where the word is none of the simulator, a value is only a
// name when that file is there
NamedFiles::Kind NamedFiles::kind_of(string_view before) {
    before = trim_end(before);
    if (before.empty() || string_view("eEfF").find(before.back()) == string_view::npos) {
        return Kind::None; // (a library has millions of values)
    }
    size_t at = before.size();
    while (at > 0 && is_word(before[at - 1])) --at;
    const string word = ascii_lower(before.substr(at));
    if (is_one_of(word,
                  {"file", "pwlfile", "tstonefile", "citifile", "rfmfile", "bnpfile", "rlgcfile",
                   "ba_file", "sim_dspf", "sim_spef", "sim_dspf_active", "sim_spef_active"})) {
        return Kind::File;
    }
    return word.size() > 4 && word.compare(word.size() - 4, 4, "file") == 0 ? Kind::Perhaps
                                                                            : Kind::None;
}

// What stands at the start of `text`: `'in.txt' r=0`, `str('in.txt')`. Empty: no name
NamedFiles::Name NamedFiles::name_at(string_view text) {
    text = trim(text);
    if (starts_with_ignore_case(text, "str")) {
        const string_view inside = trim_start(text.substr(3));
        if (!inside.empty() && inside[0] == '(') text = trim_start(inside.substr(1));
    }
    const bool is_quoted = !text.empty() && (text[0] == '\'' || text[0] == '"');
    const string_view name = name_behind(text);
    // (`$`: a comment; `\`: the line goes on; `'str(name)'`: a formula)
    const bool is_other = is_quoted ? starts_with_ignore_case(name, "str(")
                                    : name == "\\" || name.substr(0, 1) == "$";
    return {is_other ? string_view() : name, is_quoted};
}

// Calls f(name, kind) for each one in the lines of `text`
template <class F>
void NamedFiles::for_each_name(string_view text, string_view known, const F& f) {
    Kind open = Kind::None; // the name of such a file has not come yet: it is in a line that goes
                            // on with the statement
    bool has_own = false;   // the statement gives parameters of a person their values
    bool goes_on =
        false; // the line before ends with a `\`: this one is a part of it, and blank in `known`
    while (!text.empty()) {
        string_view line = trim(take(text));
        LineKind kind = line_kind(take(known));
        if (goes_on && kind == LineKind::Blank) kind = LineKind::Plus;
        const bool is_first = kind == LineKind::Statement;
        goes_on = false;
        if (line.empty() || (!is_first && kind != LineKind::Plus)) continue;
        goes_on = line.back() == '\\';
        if (is_first) {
            open = starts_with_ignore_case(line, ".hdl") ? Kind::Module : Kind::None;
            has_own = starts_with_ignore_case(line, "x") || starts_with_ignore_case(line, ".par") ||
                      starts_with_ignore_case(line, ".sub") ||
                      starts_with_ignore_case(line, ".mac");
        }
        line.remove_prefix(is_first ? (open == Kind::Module ? 4 : 0) : line[0] == '+');
        const auto is_name = [&](string_view at, Kind what) {
            const Name name = name_at(at);
            if (!name.text.empty()) f(name, what);
            return !name.text.empty();
        };
        if (open != Kind::None) {
            const Kind what = open;
            if (is_name(line, what)) open = Kind::None;
            if (what == Kind::Module) continue;
        }
        for (size_t is = line.find('='); is != string_view::npos; is = line.find('=', is + 1)) {
            const string_view before = line.substr(0, is);
            Kind what = kind_of(before);
            if (what == Kind::None) continue;
            if (has_own) what = Kind::Perhaps;
            Quotes quotes;
            if (dollar_comment(before, quotes) != kNotFound) break;
            if (!is_name(line.substr(is + 1), what)) open = what;
        }
    }
}

string_view name_behind(string_view text) {
    text = trim(text);
    if (text.empty()) return text;
    if (text[0] == '\'' || text[0] == '"') {
        return text.substr(1, std::min(text.find(text[0], 1), text.size()) - 1);
    }
    return text.substr(0, text.find_first_of(" \t\r\n"));
}

bool is_there(const string& path) {
    std::error_code none;
    return std::filesystem::exists(path, none);
}

bool is_full_path(string_view path) {
    return !path.empty() && (path[0] == '/' || path[0] == '$' || path[0] == '~');
}

void NamedFiles::complete(string& text, size_t from, string_view known, const string& folder) {
    string now; // (in one go: a cell can have thousands of them)
    const char *done = text.data() + from, *end = text.data() + text.size();
    for_each_name(string_view(text).substr(from), known, [&](Name name, Kind kind) {
        const string full = in_full(name, kind, folder);
        if (full.empty()) return;
        now.append(done, name.text.data()).append(full);
        done = name.text.data() + name.text.size();
    });
    if (now.empty()) return;
    now.append(done, end);
    text.replace(from, string::npos, now);
}

// Its full path; "": it stays as it is written. `name`: what of it is the path
string NamedFiles::in_full(Name& name, Kind kind, const string& folder) {
    const string_view path = kind == Kind::Module ? name.text : path_in(name.text, folder);
    string full = find(folder, string(path), kind == Kind::Module);
    if (full.empty()) {
        if (kind == Kind::Perhaps || (kind == Kind::File && !name.is_quoted)) {
            return ""; // (a word without quotes can be a parameter)
        }
        if (path != name.text) {
            return missing_.emplace(name.text), ""; // (nobody knows which part of it is the path)
        }
        full = not_here(path, join_path(folder, string(path)));
    }
    if (kind == Kind::Module) add_modules(full);
    name.text = path;
    return full;
}

// `sim_dspf='xamp amp.spf'`: this file is for one cell. (A path can have a blank, too: then a file
// with all of the name is there)
string_view NamedFiles::path_in(string_view name, const string& folder) const {
    const size_t blank = name.find_last_of(" \t");
    return blank == string_view::npos || !find(folder, string(name), false).empty()
               ? name
               : name.substr(blank + 1);
}

string NamedFiles::not_here(string_view written, const string& path) {
    count_from_home_ = count_from_home_ || has_search_;
    return *missing_.insert(has_search_ || is_full_path(written) ? string(written) : path).first;
}

void NamedFiles::look_at(string_view text, const string& folder) {
    for_each_name(text, text, [&](const Name& name, Kind kind) {
        look_at_name(kind == Kind::Module ? name.text : path_in(name.text, folder), folder,
                     kind == Kind::Module);
    });
}

void NamedFiles::look_at_name(string_view name, const string& folder, bool is_module) {
    const string path(name);
    if (is_module) add_modules(find(folder, path, true));
    if (count_from_home_ || is_full_path(path)) return;
    count_from_home_ =
        find_in(folder, path, is_module).empty() && !find_in(home_, path, is_module).empty();
}

string NamedFiles::find_in(const string& folder, const string& name, bool is_module) const {
    std::error_code none;
    const auto is_file = [&](const string& path) {
        return is_there(path) && !std::filesystem::is_directory(path, none);
    };
    const string path = join_path(folder, name);
    if (is_file(path)) return usual_(path);
    return is_module && is_file(path + ".va") ? usual_(path + ".va") : "";
}

// It is beside the file that names it, or where the simulator runs. "": it is not there
string NamedFiles::find(const string& folder, const string& name, bool is_module) const {
    const string beside = find_in(folder, name, is_module);
    return beside.empty() ? find_in(home_, name, is_module) : beside;
}

void NamedFiles::add_modules(const string& path) {
    string text, error;
    if (!is_regular_file(path, error) || !read_file(path, text, error)) return;
    for (size_t at = text.find("module"); at != string::npos; at = text.find("module", at + 6)) {
        if (at > 0 && is_word(text[at - 1])) continue; // (`endmodule`)
        const size_t start = text.find_first_not_of(" \t\r\n", at + 6),
                     end = std::min(text.find_first_of(" \t\r\n(;", start), text.size());
        if (start != string::npos && start > at + 6) {
            modules_.insert(ascii_lower(string_view(text).substr(start, end - start)));
        }
    }
}

} // namespace spice::view
