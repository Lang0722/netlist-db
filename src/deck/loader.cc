// The loader of a deck: it reads the top files and every file that they
// include, each one once, and parses them on a pool of threads.
//
// How the work flows
//
//   parse_deck          starts one task for each top file
//   a task              reads one file and parses it (parse_file)
//   the parser          finds an include line and calls request_include,
//                       which starts the task of the included file
//   parse_deck          waits for all tasks, then looks for the files that
//                       were not found in the folders of `.option search`
//   parse_deck          puts the result in the order of the deck
//                       (deck_order.h)
//
// A file is known by its path and, for a `.lib` call, its section. The
// first include line that names a file claims it: the file gets its place
// in the list of files, and one task reads it. Every other include line
// of that file gets the same place. So an include cycle (`a` includes `b`,
// `b` includes `a`) ends there.
//
// One mutex guards the lists of the loader. A task holds it only to look
// up or add an entry, never while it reads or parses.
//
// Which task claims a file, and so the order of the lists, depends on the
// timing of the threads. Nothing of that is left in the result: see
// put_in_deck_order.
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
    std::string file_name;    // the name on the line
    IncludePath where;        // where the file is
    bool has_section = false; // a `.lib 'file' section` line
    std::string section;
    std::uint32_t line = 0; // the index of the line in Loader::includes_
};

// The text that the parse of a file (or of a `.lib` section) reads, and
// what was found when it was decoded.
struct SourceText {
    std::string text;
    std::uint32_t first_line = 1; // the line of the file where `text` starts
    bool joined = false;          // a supplied text: its `\` lines are joined
    std::uint32_t lone_cr = 0;    // the first line that a lone CR ends, or 0
    std::uint32_t non_utf8 = 0;   // the first line with bytes that are not UTF-8, or 0
};

// A library file whose sections are loaded: read once for all of them.
struct Library {
    std::once_flag read_once;
    std::unique_ptr<LibFile> file; // null when it cannot be read: see `error`
    std::string error;
};

// The name that a file is known by: its path, and its section.
std::string identity(const std::string& path, bool has_section, const std::string& section) {
    if (!has_section) return path;
    return path + '\0' + section; // (no path holds a NUL)
}

unsigned thread_count(const ParseOptions& options) {
    if (options.threads != 0) return options.threads;
    unsigned processors = std::thread::hardware_concurrency();
    return processors == 0 ? 1 : processors;
}

class Loader {
  public:
    Loader(const std::vector<TopFile>& tops, const ParseOptions& options);

    Deck load();

    // An include line of a file in `folder`: see IncludeSink. Called by
    // the parsers, on any thread.
    std::uint32_t request_include(const std::string& folder, string_view file_name,
                                  bool has_section, std::string section, Pos pos);

  private:
    // --- tasks
    void start_top_files();
    void load_include(const IncludeRequest& request);
    void start_include(IncludeRequest request);

    // --- one file
    // The place of the file in `files_`. `is_new` is set when this call
    // claimed it: the caller then reads it.
    std::uint32_t claim(const std::string& path, bool has_section, const std::string& section,
                        bool& is_new);
    // Reads and parses the claimed file `index`. When it cannot be read,
    // the file is marked as failed, with the reason.
    void read_and_parse(std::uint32_t index, bool top);
    bool read_text(const SourceFile& file, bool top, SourceText& source, ReadFailure& failure);
    bool read_whole_text(const SourceFile& file, bool top, SourceText& source,
                         std::string& error);
    bool read_section_text(const SourceFile& file, SourceText& source, ReadFailure& failure);
    const LibFile* library(const std::string& path, std::string& error);

    // --- `.lib` overrides and `.option search`
    std::string overridden_section(const std::string& file_name, std::string section);
    void search_includes();
    std::vector<std::string> search_folders();
    void add_search_folders(const Scope& scope, const SourceFile& file, std::size_t depth,
                            std::vector<bool>& seen, std::vector<std::string>& folders);
    bool find_in_search_folders(const std::vector<std::string>& folders,
                                const std::string& file_name, IncludePath& where);

    Deck finish();

    const std::vector<TopFile>& tops_;
    const ParseOptions& options_;
    // Where a relative include is looked for, after the folder of the file
    // that includes it: the folders of the top files, then the working
    // folder.
    std::vector<std::string> roots_;

    std::mutex mutex_; // guards every member below
    std::vector<std::unique_ptr<SourceFile>> files_;
    std::unordered_map<std::string, std::uint32_t> file_by_identity_;
    // The files that could not be read, with the reason
    std::unordered_map<std::uint32_t, ReadFailure> failed_;
    std::vector<std::uint32_t> top_files_;
    std::vector<LoadedInclude> includes_; // by Include::request
    // The includes whose file is not found so far: they wait for the
    // folders of `.option search`.
    std::vector<IncludeRequest> waiting_;
    std::map<std::string, std::unique_ptr<Library>> libraries_;
    std::vector<bool> override_matched_;

    TaskPool pool_; // (the last member: its threads stop first)
};

// The include lines of one file go to the loader with the folder of that
// file, where its includes are looked for first.
class FileIncludes : public IncludeSink {
  public:
    FileIncludes(Loader& loader, std::string folder)
        : loader_(loader), folder_(std::move(folder)) {}

    std::uint32_t request_include(string_view file_name, bool has_section, std::string section,
                                  Pos pos) override {
        return loader_.request_include(folder_, file_name, has_section, std::move(section), pos);
    }

  private:
    Loader& loader_;
    std::string folder_;
};

Loader::Loader(const std::vector<TopFile>& tops, const ParseOptions& options)
    : tops_(tops),
      options_(options),
      top_files_(tops.size(), kNoFile),
      override_matched_(options.lib_overrides.size(), false),
      pool_(thread_count(options)) {
    for (const TopFile& top : tops) {
        std::string folder = folder_of(top.path);
        if (roots_.empty() || roots_.back() != folder) roots_.push_back(folder);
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

// The top files are claimed here, before any task runs. So a top file that
// another file includes is always read as a top file, under the path that
// was given.
void Loader::start_top_files() {
    std::vector<std::uint32_t> to_read;
    for (std::size_t top = 0; top < tops_.size(); ++top) {
        bool is_new = false;
        const std::string& section = tops_[top].section;
        top_files_[top] = claim(tops_[top].path, !section.empty(), section, is_new);
        if (is_new) to_read.push_back(top_files_[top]); // (not new: given twice)
    }
    for (std::uint32_t index : to_read) {
        pool_.run([this, index] { read_and_parse(index, true); });
    }
}

void Loader::load_include(const IncludeRequest& request) {
    bool is_new = false;
    std::uint32_t index =
        claim(request.where.path, request.has_section, request.section, is_new);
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
                                      bool has_section, std::string section, Pos pos) {
    IncludeRequest request;
    request.file_name = std::string(file_name);
    request.has_section = has_section;
    // (an override can choose another section)
    if (has_section) request.section = overridden_section(request.file_name, std::move(section));
    request.where = include_path(roots_, folder, request.file_name);
    bool found = file_exists(request.where.path);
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

std::uint32_t Loader::claim(const std::string& path, bool has_section,
                            const std::string& section, bool& is_new) {
    // One file can be reached by paths spelled in other ways
    // (`sub/../main.sp`, a link to its folder): it is one file with one
    // parse.
    std::string name = identity(path, has_section, section);
    std::string canonical = canonical_path(path);
    std::string canonical_name = canonical.empty() ? "" : identity(canonical, has_section, section);

    std::lock_guard<std::mutex> lock(mutex_);
    auto known = file_by_identity_.find(name);
    if (known == file_by_identity_.end() && !canonical_name.empty()) {
        known = file_by_identity_.find(canonical_name);
    }
    if (known != file_by_identity_.end()) {
        std::uint32_t index = known->second;
        file_by_identity_[name] = index;
        is_new = false;
        return index;
    }
    std::uint32_t index = static_cast<std::uint32_t>(files_.size());
    files_.push_back(std::make_unique<SourceFile>());
    files_.back()->path = path;
    files_.back()->section = section;
    file_by_identity_[name] = index;
    if (!canonical_name.empty()) file_by_identity_[canonical_name] = index;
    is_new = true;
    return index;
}

void Loader::read_and_parse(std::uint32_t index, bool top) {
    SourceFile* file = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        file = files_[index].get();
    }
    // From here on, only this task uses `*file`, until the deck is loaded.
    SourceText source;
    ReadFailure failure;
    if (!read_text(*file, top, source, failure)) {
        std::lock_guard<std::mutex> lock(mutex_);
        failed_.emplace(index, std::move(failure));
        return;
    }
    if (source.non_utf8 != 0) {
        file->root.diagnostics.push_back(messages::encoding(source.non_utf8));
    }
    if (source.lone_cr != 0) file->root.diagnostics.push_back(messages::lone_cr(source.lone_cr));
    file->non_utf8_line = source.non_utf8;
    file->lone_cr_line = source.lone_cr;
    file->text = source.joined ? std::move(source.text)
                               : join_continued_lines(std::move(source.text));

    file->first_line = source.first_line;

    FileParseOptions parse;
    parse.top = top;
    // Only a top file that is a whole file has a title line.
    bool has_title_line = top && file->section.empty();
    parse.title_line = has_title_line ? options_.title_line : TitleLine::No;
    parse.skip_prot = options_.skip_prot;
    parse.first_line = source.first_line;
    FileIncludes includes(*this, folder_of(file->path));
    parse_file(*file, parse, includes);
}

bool Loader::read_text(const SourceFile& file, bool top, SourceText& source,
                       ReadFailure& failure) {
    if (!file.section.empty()) return read_section_text(file, source, failure);
    return read_whole_text(file, top, source, failure.reason);
}

// The text of a file that is read as a whole: the text that the caller
// supplies for it (ParseOptions::supply), else the bytes of the file.
bool Loader::read_whole_text(const SourceFile& file, bool top, SourceText& source,
                             std::string& error) {
    // (a top file is read as it is; an include line must name a regular file)
    if (!top && !is_regular_file(file.path, error)) return false;
    DecodedText decoded;
    SuppliedText supplied;
    if (options_.supply && options_.supply(file.path, supplied)) {
        if (!supplied.error.empty()) {
            error = std::move(supplied.error);
            return false;
        }
        decoded = std::move(supplied.text);
        source.joined = true;
    } else {
        std::string bytes;
        if (!read_file(file.path, bytes, error)) return false;
        decoded = decode_bytes(std::move(bytes));
    }
    source.text = std::move(decoded.text);
    source.lone_cr = decoded.lone_cr.empty() ? 0 : decoded.lone_cr.front();
    source.non_utf8 = decoded.first_non_utf8;
    return true;
}

// The text of a `.lib` section. Its lines are counted in the file, and
// only what is inside the section is reported.
bool Loader::read_section_text(const SourceFile& file, SourceText& source,
                               ReadFailure& failure) {
    const LibFile* lib = library(file.path, failure.reason);
    if (lib == nullptr) return false;
    std::uint32_t lines_before = 0;
    if (!lib->section(file.section, source.text, lines_before)) {
        failure.no_section = true;
        return false;
    }
    source.first_line = lines_before + 1;
    std::uint32_t last_line = source.first_line + count_lines(source.text);

    // the first lone CR inside the section
    const std::vector<std::uint32_t>& lone_cr = lib->text().lone_cr;
    auto first_inside = std::lower_bound(lone_cr.begin(), lone_cr.end(), source.first_line);
    if (first_inside != lone_cr.end() && *first_inside <= last_line) {
        source.lone_cr = *first_inside;
    }
    blank_section_lines(source.text);
    // the first line inside the section with bytes that are not UTF-8
    if (lib->text().first_non_utf8 != 0) {
        std::size_t at = find_raw_byte(source.text);
        if (at != std::string::npos) {
            source.non_utf8 =
                source.first_line + count_lines(string_view(source.text).substr(0, at));
        }
    }
    return true;
}

const LibFile* Loader::library(const std::string& path, std::string& error) {
    // (one library, however its path is spelled)
    std::string name = canonical_path(path);
    if (name.empty()) name = path;
    Library* library = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::unique_ptr<Library>& entry = libraries_[name];
        if (!entry) entry = std::make_unique<Library>();
        library = entry.get();
    }
    std::call_once(library->read_once, [&] {
        std::string bytes;
        if (is_regular_file(path, library->error) && read_file(path, bytes, library->error)) {
            library->file = std::make_unique<LibFile>(decode_bytes(std::move(bytes)));
        }
    });
    if (!library->file) error = library->error;
    return library->file.get();
}

// ------------------------------------------------------- `.lib` overrides

// The section that `.lib '<file_name>' <section>` loads (`section` is in
// lower case): the `to` section of the first override whose file name is
// the file name of `file_name` and whose `from` section is `section`, else
// `section`.
std::string Loader::overridden_section(const std::string& file_name, std::string section) {
    if (options_.lib_overrides.empty()) return section;
    std::string name = file_name_lowercase(file_name);
    if (name.empty()) return section;
    for (std::size_t k = 0; k < options_.lib_overrides.size(); ++k) {
        const LibOverride& override = options_.lib_overrides[k];
        if (file_name_lowercase(override.file) != name) continue;
        if (!equals_ignore_case(override.from, section)) continue;
        std::lock_guard<std::mutex> lock(mutex_);
        override_matched_[k] = true;
        return ascii_lower(override.to);
    }
    return section;
}

// -------------------------------------------------------- `.option search`

// Reads the includes that were not found, from the folders of `.option
// search`. A file found there can set more folders, and have such includes
// of its own, so this goes round until none is waiting. When no folder has
// a file, it is read as written, which gives its error.
void Loader::search_includes() {
    for (;;) {
        std::vector<IncludeRequest> waiting;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            waiting.swap(waiting_);
        }
        if (waiting.empty()) return;

        std::vector<std::string> folders = search_folders();
        std::vector<IncludeRequest> found;
        std::vector<IncludeRequest> not_found;
        for (IncludeRequest& request : waiting) {
            if (find_in_search_folders(folders, request.file_name, request.where)) {
                found.push_back(std::move(request));
            } else {
                not_found.push_back(std::move(request));
            }
        }
        if (found.empty()) {
            for (IncludeRequest& request : not_found) start_include(std::move(request));
        } else {
            // The files found now can set more folders: the others wait.
            {
                std::lock_guard<std::mutex> lock(mutex_);
                for (IncludeRequest& request : not_found) waiting_.push_back(std::move(request));
            }
            for (IncludeRequest& request : found) start_include(std::move(request));
        }
        pool_.wait();
    }
}

// The folders of the `.option search` items of the files parsed so far,
// from the top files down, in the order of the deck. HSPICE takes them in
// that order, the first one that has the file wins, and an item counts in
// any file and in a subckt.
//
// (No task runs while this is called, so the files are read without the
// mutex.)
std::vector<std::string> Loader::search_folders() {
    std::vector<std::string> folders;
    std::vector<bool> seen(files_.size(), false);
    for (std::uint32_t top : top_files_) {
        if (seen[top]) continue;
        seen[top] = true;
        add_search_folders(files_[top]->root, *files_[top], 0, seen, folders);
    }
    return folders;
}

void Loader::add_search_folders(const Scope& scope, const SourceFile& file, std::size_t depth,
                                std::vector<bool>& seen, std::vector<std::string>& folders) {
    for (Record record : scope.order) {
        if (record.kind == RecordKind::Option) {
            const Option& option = scope.options[record.index];
            if (equals_ignore_case(text_of(file.text, option.name), "search") &&
                option.value.is_expr()) {
                folders.emplace_back(text_of(file.text, option.value.as_expr()));
            }
        } else if (record.kind == RecordKind::Subckt) {
            add_search_folders(scope.subckts[record.index].body, file, depth, seen, folders);
        } else if (record.kind == RecordKind::Include) {
            std::uint32_t included = includes_[scope.includes[record.index].request].file;
            if (included == kNoFile || seen[included] || depth >= kMaxIncludeDepth) continue;
            seen[included] = true;
            add_search_folders(files_[included]->root, *files_[included], depth + 1, seen,
                               folders);
        }
    }
}

// Sets `where` to the file `file_name` in the first of `folders` that has
// it. False when none has it.
bool Loader::find_in_search_folders(const std::vector<std::string>& folders,
                                    const std::string& file_name, IncludePath& where) {
    for (const std::string& folder : folders) {
        for (const std::string& root : roots_) {
            std::string search_folder = join_path(root, folder);
            std::string path = join_path(search_folder, name_in(search_folder, file_name));
            if (!file_exists(path)) continue;
            where.path = std::move(path);
            where.in_including_folder = false;
            return true;
        }
    }
    return false;
}

// ------------------------------------------------------------- the result

Deck Loader::finish() {
    // A top file that cannot be read keeps its place, with the error.
    for (std::uint32_t top : top_files_) {
        auto failure = failed_.find(top);
        if (failure == failed_.end()) continue;
        std::vector<Diagnostic>& diagnostics = files_[top]->root.diagnostics;
        if (!diagnostics.empty()) continue;
        const SourceFile& file = *files_[top];
        diagnostics.push_back(failure->second.no_section
                                  ? messages::no_lib_section(file.path, file.section)
                                  : messages::io(failure->second.reason));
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

Deck parse_deck(const std::vector<TopFile>& tops, const ParseOptions& options) {
    Loader loader(tops, options);
    return loader.load();
}

Deck parse_deck(const std::vector<std::string>& paths, const ParseOptions& options) {
    std::vector<TopFile> tops;
    for (const std::string& path : paths) tops.push_back({path, ""});
    return parse_deck(tops, options);
}

} // namespace spice
