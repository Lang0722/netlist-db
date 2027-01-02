// The loader of a deck: reads and parses the top files and every file they
// include on a pool of threads, one task per file.
//
// A file (its path and, for a `.lib` call, its section) is claimed by the
// first include line that names it; every other line gets the same file, so
// an include cycle ends there. One mutex guards the lists, held only to look
// up or add an entry. The claim order depends on thread timing and is undone
// by put_in_deck_order.
#include <algorithm>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "deck/deck_order.h"
#include "deck/lib_file.h"
#include "deck/paths.h"
#include "deck/task_pool.h"
#include "messages.h"
#include "parse/file_parser.h"
#include "spice/parser.h"
#include "text/chars.h"
#include "text/decode.h"

namespace spice {

namespace {

using std::string_view;

constexpr std::uint32_t kNoFile = IncludeResult::kNoFile;

// One include line whose file is to be read
struct IncludeRequest {
    std::string file_name;  // the name on the line
    IncludePath where;      // where the file is
    std::string section;    // of a `.lib 'file' section` line, else empty
    std::uint32_t line = 0; // the index of the line in Loader::includes_
};

// A library file, read once for all the sections loaded from it
struct Library {
    std::once_flag read_once;
    std::unique_ptr<LibFile> file; // null when it cannot be read: see `error`
    std::string error;
};

// One name for a file, however its path is spelled (`sub/../main.sp`, a link
// to its folder)
std::string file_key(const std::string& path) {
    std::string canonical = canonical_path(path);
    return canonical.empty() ? path : canonical;
}

unsigned thread_count(const ParseOptions& options) {
    if (options.threads != 0) return options.threads;
    unsigned processors = std::thread::hardware_concurrency();
    return processors == 0 ? 1 : processors;
}

// Where the text of a file is not as the file has it: the first line (0: none)
struct TextNotes {
    bool is_binary = false;     // no line of it: the file is no text
    std::uint32_t non_utf8 = 0; // with bytes that are not UTF-8
    std::uint32_t lone_cr = 0;  // that a lone CR ends
    // Each line with a `;` comment
    std::vector<std::uint32_t> semicolon;
};

// Adds a diagnostic about the text of `file` at the line `line` of the file
void add_note(SourceFile& file, Diagnostic note, std::uint32_t line) {
    std::size_t at = 0;
    for (std::uint32_t k = file.first_line; k < line; ++k) {
        const std::size_t newline = file.text.find('\n', at);
        if (newline == kNotFound) break;
        at = newline + 1;
    }
    note.pos = Pos{at, line};
    file.root.diagnostics.push_back(std::move(note));
}

// One error for the `;` comments on `lines` of a parsed file, at the first one
// that HSPICE reads: it reads neither the title line nor the lines after `.end`
void add_semicolon_error(SourceFile& file, const std::vector<std::uint32_t>& lines) {
    const bool has_title = file.has_title_info && file.title_info.skipped;
    auto first = lines.begin();
    if (has_title && first != lines.end() && *first == 1) ++first;
    if (first == lines.end() || (file.has_after_end && *first > file.after_end.line)) return;
    add_note(file, messages::semicolon(), *first);
    Diagnostic& error = file.root.diagnostics.back();
    const string_view line = string_view(file.text).substr(error.pos.start);
    Quotes quotes;
    const std::size_t column = dollar_comment(line.substr(0, line.find('\n')), quotes);
    if (column == kNotFound) return;
    error.at = Span(error.pos.start + column, error.pos.start + column + 1, *first);
}

// ParseOptions::stand_ins, by the one spelling of their paths
class StandIns {
  public:
    explicit StandIns(const std::vector<StandIn>& given) {
        for (const StandIn& one : given) texts_.emplace(one_spelling(one.path), one.text);
    }

    // The file that is read for `path`: most often `path` itself
    const std::string& file_for(const std::string& path) const {
        if (texts_.empty()) return path;
        const auto found = texts_.find(one_spelling(path));
        return found == texts_.end() ? path : found->second;
    }

  private:
    std::unordered_map<std::string, std::string> texts_;
};

class Loader {
  public:
    Loader(const std::vector<TopFile>& tops, const ParseOptions& options);

    Deck load();

    // IncludeSink for a file in `folder`, called on any thread
    std::uint32_t request_include(const std::string& folder, string_view file_name,
                                  std::string section, Pos pos);

  private:
    // --- tasks
    void start_top_files();
    void load_include(const IncludeRequest& request);
    void start_include(IncludeRequest request);

    // --- one file
    // The index in `files_`; `is_new` when this call claimed it, and the
    // caller then reads it
    std::uint32_t claim(const std::string& path, const std::string& section, bool& is_new);
    // A file that cannot be read goes to `failed_` with the reason
    void read_and_parse(std::uint32_t index, bool top);
    bool read_whole_text(SourceFile& file, bool top, TextNotes& notes, std::string& error);
    bool read_section_text(SourceFile& file, const std::string& key, TextNotes& notes,
                           ReadFailure& failure);
    const LibFile* library(const std::string& path, const std::string& key, std::string& error);

    // --- `.lib` overrides and `.option search`
    std::string overridden_section(const std::string& file_name, std::string section);
    void search_includes();
    std::vector<std::string> search_folders();
    bool find_in_search_folders(const std::vector<std::string>& folders,
                                const std::string& file_name, IncludePath& where);

    Deck finish();

    const std::vector<TopFile>& tops_;
    const ParseOptions& options_;
    const StandIns stand_ins_;
    const HasFile has_file_;
    // Where a relative include is looked for after the including file's
    // folder: the folders of the top files, then the working folder
    std::vector<std::string> roots_;

    std::mutex mutex_; // guards every member below
    std::vector<std::unique_ptr<SourceFile>> files_;
    std::vector<std::string> keys_;                              // of `files_`: file_key
    std::unordered_map<std::string, std::uint32_t> file_by_key_; // with its section
    std::unordered_map<std::uint32_t, ReadFailure> failed_;
    std::vector<std::uint32_t> top_files_;
    std::vector<LoadedInclude> includes_; // by Include::request
    // Includes not found so far, waiting for the folders of `.option search`
    std::vector<IncludeRequest> waiting_;
    std::map<std::string, std::unique_ptr<Library>> libraries_;
    std::vector<bool> override_matched_;

    TaskPool pool_; // the last member: its threads stop first
};

// Sends the include lines of one file with the file's folder
class FileIncludes : public IncludeSink {
  public:
    FileIncludes(Loader& loader, std::string folder)
        : loader_(loader), folder_(std::move(folder)) {}

    std::uint32_t request_include(string_view file_name, std::string section, Pos pos) override {
        return loader_.request_include(folder_, file_name, std::move(section), pos);
    }

  private:
    Loader& loader_;
    std::string folder_;
};

Loader::Loader(const std::vector<TopFile>& tops, const ParseOptions& options)
    : tops_(tops), options_(options), stand_ins_(options.stand_ins),
      has_file_([this](const std::string& path) { return file_exists(stand_ins_.file_for(path)); }),
      top_files_(tops.size(), kNoFile), override_matched_(options.lib_overrides.size(), false),
      pool_(thread_count(options)) {
    for (const TopFile& top : tops) {
        std::string folder = folder_of(top.path);
        if (std::find(roots_.begin(), roots_.end(), folder) == roots_.end()) {
            roots_.push_back(folder);
        }
    }
    std::error_code no_working_folder;
    std::string working_folder = std::filesystem::current_path(no_working_folder).string();
    if (!no_working_folder) roots_.push_back(working_folder);
}

Deck Loader::load() {
    start_top_files();
    pool_.wait();
    search_includes();
    return finish();
}

// ------------------------------------------------------------------ tasks

// Claimed before any task runs, so a top file that another file includes is
// read as a top file under the path given
void Loader::start_top_files() {
    std::vector<std::uint32_t> to_read;
    for (std::size_t top = 0; top < tops_.size(); ++top) {
        bool is_new = false;
        top_files_[top] = claim(tops_[top].path, tops_[top].section, is_new);
        if (is_new) to_read.push_back(top_files_[top]); // not new: given twice
    }
    for (std::uint32_t index : to_read) {
        pool_.run([this, index] { read_and_parse(index, true); });
    }
}

void Loader::load_include(const IncludeRequest& request) {
    bool is_new = false;
    std::uint32_t index = claim(request.where.path, request.section, is_new);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        includes_[request.line].file = index;
        includes_[request.line].where = request.where;
    }
    if (is_new) read_and_parse(index, false);
}

void Loader::start_include(IncludeRequest request) {
    pool_.run([this, request = std::move(request)] { load_include(request); });
}

std::uint32_t Loader::request_include(const std::string& folder, string_view file_name,
                                      std::string section, Pos pos) {
    IncludeRequest request;
    request.file_name = std::string(file_name);
    // An override can choose another section
    if (!section.empty()) {
        request.section = overridden_section(request.file_name, std::move(section));
    }
    const bool found = find_include(roots_, folder, request.file_name, request.where, has_file_);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        request.line = static_cast<std::uint32_t>(includes_.size());
        includes_.emplace_back();
        includes_.back().pos = pos;
        if (!found) {
            waiting_.push_back(request);
            return request.line;
        }
    }
    std::uint32_t line = request.line;
    start_include(std::move(request));
    return line;
}

// --------------------------------------------------------------- one file

std::uint32_t Loader::claim(const std::string& path, const std::string& section, bool& is_new) {
    std::string key = file_key(path);
    std::lock_guard<std::mutex> lock(mutex_);
    const auto index = static_cast<std::uint32_t>(files_.size());
    const auto claimed = file_by_key_.emplace(key + '\0' + section, index); // no path has a NUL
    is_new = claimed.second;
    if (is_new) {
        keys_.push_back(std::move(key));
        files_.push_back(std::make_unique<SourceFile>());
        files_.back()->path = path;
        files_.back()->section = section;
    }
    return claimed.first->second;
}

void Loader::read_and_parse(std::uint32_t index, bool top) {
    SourceFile* file = nullptr;
    std::string key;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        file = files_[index].get();
        key = keys_[index];
    }
    // From here on only this task uses `*file`, until the deck is loaded
    ReadFailure failure;
    TextNotes notes;
    const bool read = file->section.empty() ? read_whole_text(*file, top, notes, failure.reason)
                                            : read_section_text(*file, key, notes, failure);
    if (!read) {
        std::lock_guard<std::mutex> lock(mutex_);
        failed_.emplace(index, std::move(failure));
        return;
    }
    if (notes.non_utf8 != 0) add_note(*file, messages::encoding(), notes.non_utf8);
    if (notes.lone_cr != 0) add_note(*file, messages::lone_cr(), notes.lone_cr);
    file->has_backslash = file->text.find('\\') != std::string::npos;

    FileParseOptions parse;
    parse.top = top;
    // Only a top file that is a whole file has a title line
    bool has_title_line = top && file->section.empty();
    parse.title_line = has_title_line ? options_.title_line : TitleLine::No;
    parse.first_line = file->first_line;
    FileIncludes includes(*this, folder_of(file->path));
    parse_file(*file, parse, includes);
    add_semicolon_error(*file, notes.semicolon);
    if (notes.is_binary) {
        file->root.add(RecordKind::EncryptedBlock, file->root.encrypted_blocks,
                       EncryptedBlock{1, 1});
        add_note(*file, messages::encrypted_file(), 1);
    }
}

// The text supplied by ParseOptions::supply, else the bytes of the file
bool Loader::read_whole_text(SourceFile& file, bool top, TextNotes& notes, std::string& error) {
    const std::string& read_path = stand_ins_.file_for(file.path);
    // A top file is read as it is; an include line must name a regular file
    if (!top && !is_regular_file(read_path, error)) return false;
    SuppliedText source;
    if (options_.supply && options_.supply(file.path, source)) {
        error = std::move(source.error);
        if (!error.empty()) return false;
    } else {
        std::string bytes;
        if (!read_file(read_path, bytes, error)) return false;
        source.text = decode_text(std::move(bytes));
    }
    notes.is_binary = source.text.is_binary;
    file.text = std::move(source.text.text);
    file.joins = std::move(source.text.joins);
    if (!source.text.lone_cr.empty()) notes.lone_cr = source.text.lone_cr.front();
    notes.non_utf8 = source.text.first_non_utf8;
    notes.semicolon = std::move(source.text.semicolon);
    return true;
}

// Lines are counted in the file, and only what is inside the section is
// reported
bool Loader::read_section_text(SourceFile& file, const std::string& key, TextNotes& notes,
                               ReadFailure& failure) {
    const LibFile* lib = library(file.path, key, failure.reason);
    if (lib == nullptr) return false;
    notes.is_binary = lib->text().is_binary;
    if (notes.is_binary) return true; // (the section can be in it)
    std::string text;
    std::uint32_t lines_before = 0;
    if (!lib->section(file.section, text, lines_before)) {
        failure.no_section = true;
        return false;
    }
    file.first_line = lines_before + 1;
    const std::uint32_t last_line = file.first_line + count_lines(text);

    auto inside = [&](const std::vector<std::uint32_t>& lines) {
        const auto first = std::lower_bound(lines.begin(), lines.end(), file.first_line);
        return std::vector<std::uint32_t>(first, std::upper_bound(first, lines.end(), last_line));
    };
    const std::vector<std::uint32_t> lone_cr = inside(lib->text().lone_cr);
    if (!lone_cr.empty()) notes.lone_cr = lone_cr.front();
    notes.semicolon = inside(lib->text().semicolon);
    blank_section_lines(text);
    if (lib->text().first_non_utf8 != 0) {
        std::size_t at = find_raw_byte(text);
        if (at != std::string::npos) {
            notes.non_utf8 = file.first_line + count_lines(string_view(text).substr(0, at));
        }
    }
    file.text = join_continued_lines(std::move(text), file.joins);
    return true;
}

const LibFile* Loader::library(const std::string& path, const std::string& key,
                               std::string& error) {
    Library* library = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::unique_ptr<Library>& entry = libraries_[key];
        if (!entry) entry = std::make_unique<Library>();
        library = entry.get();
    }
    std::call_once(library->read_once, [&] {
        std::string bytes;
        const std::string& read_path = stand_ins_.file_for(path);
        if (is_regular_file(read_path, library->error) &&
            read_file(read_path, bytes, library->error)) {
            library->file = std::make_unique<LibFile>(decode_bytes(std::move(bytes)));
        }
    });
    if (!library->file) error = library->error;
    return library->file.get();
}

// ------------------------------------------------------- `.lib` overrides

// The section that `.lib '<file_name>' <section>` loads (`section` in lower
// case): the `to` of the first matching override, else `section`
std::string Loader::overridden_section(const std::string& file_name, std::string section) {
    if (options_.lib_overrides.empty()) return section;
    for (std::size_t k = 0; k < options_.lib_overrides.size(); ++k) {
        const LibOverride& override = options_.lib_overrides[k];
        const string_view file = spice::file_name(override.file);
        if (!(file.empty() || equals_ignore_case(file, spice::file_name(file_name))) ||
            !equals_ignore_case(override.from, section) || override.to.empty()) {
            continue;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        override_matched_[k] = true;
        return ascii_lower(override.to);
    }
    return section;
}

// -------------------------------------------------------- `.option search`

// Reads the includes not found, from the folders of `.option search`. A file
// found there can set more folders and wait for some itself, so this goes
// round until none waits. A file no folder has is read as written, which
// gives its error. No task runs between two rounds, so there is no lock.
void Loader::search_includes() {
    while (!waiting_.empty()) {
        std::vector<IncludeRequest> waiting;
        waiting.swap(waiting_);
        const std::vector<std::string> folders = search_folders();
        std::vector<IncludeRequest> found;
        for (IncludeRequest& request : waiting) {
            bool here = find_in_search_folders(folders, request.file_name, request.where);
            (here ? found : waiting_).push_back(std::move(request));
        }
        // The files found now can set more folders: the others wait
        if (found.empty()) found.swap(waiting_);
        for (IncludeRequest& request : found) start_include(std::move(request));
        pool_.wait();
    }
}

// The `.option search` folders of the files parsed so far, in deck order:
// HSPICE takes the first that has the file, and an item counts in any file
// and in a subckt. No task runs during this call, so there is no lock.
std::vector<std::string> Loader::search_folders() {
    struct Open {
        const Scope* scope;
        const SourceFile* file;
        std::size_t next = 0; // the record to read next
    };
    std::vector<std::string> folders;
    std::vector<bool> seen(files_.size(), false);
    // The open files and bodies: a list, not the call stack, as a chain of
    // includes can be very long
    std::vector<Open> open;
    const auto open_file = [&](std::uint32_t index) {
        if (index == kNoFile || seen[index]) return;
        seen[index] = true;
        open.push_back({&files_[index]->root, files_[index].get()});
    };
    for (std::uint32_t top : top_files_) {
        open_file(top);
        while (!open.empty()) {
            const auto [scope, file, next] = open.back();
            if (next == scope->order.size()) {
                open.pop_back();
                continue;
            }
            ++open.back().next;
            const Record record = scope->order[next];
            if (record.kind == RecordKind::Option) {
                const Option& option = scope->options[record.index];
                if (equals_ignore_case(text_of(file->text, option.name), "search") &&
                    option.value.is_expr()) {
                    folders.emplace_back(text_of(file->text, option.value.text()));
                }
            } else if (record.kind == RecordKind::Subckt) {
                open.push_back({&scope->subckts[record.index].body, file});
            } else if (record.kind == RecordKind::Include) {
                open_file(includes_[scope->includes[record.index].request].file);
            }
        }
    }
    return folders;
}

// The first of `folders` that has the file; false when none has it
bool Loader::find_in_search_folders(const std::vector<std::string>& folders,
                                    const std::string& file_name, IncludePath& where) {
    for (const std::string& folder : folders) {
        for (const std::string& root : roots_) {
            if (find_in_folder(join_path(root, folder), file_name, where, has_file_)) return true;
        }
    }
    return false;
}

// ------------------------------------------------------------- the result

Deck Loader::finish() {
    // A top file that cannot be read keeps its place, with the error
    for (std::uint32_t top : top_files_) {
        auto failure = failed_.find(top);
        if (failure == failed_.end()) continue;
        std::vector<Diagnostic>& diagnostics = files_[top]->root.diagnostics;
        if (!diagnostics.empty()) continue;
        const SourceFile& file = *files_[top];
        diagnostics.push_back(failure->second.no_section
                                  ? messages::no_lib_section(file.path, file.section)
                                  : messages::io(file.path, failure->second.reason));
    }
    LoadedDeck loaded;
    loaded.files = std::move(files_);
    loaded.top_files = std::move(top_files_);
    loaded.includes = std::move(includes_);
    loaded.failed = std::move(failed_);

    Deck deck = put_in_deck_order(std::move(loaded));
    deck.lib_override_matched = std::move(override_matched_);
    return deck;
}

} // namespace

Deck parse_top_files(const std::vector<TopFile>& tops, const ParseOptions& options) {
    Loader loader(tops, options);
    return loader.load();
}

Deck parse_deck(const std::vector<std::string>& paths, const ParseOptions& options) {
    std::vector<TopFile> tops;
    for (const std::string& path : paths) tops.push_back({path, ""});
    return parse_top_files(tops, options);
}

} // namespace spice
