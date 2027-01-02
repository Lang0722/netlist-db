// The loader of a deck: reads and parses the top files and every file they
// include on a pool of threads, one task per file.
//
// A file (its path and, for a `.lib` call, its section) is claimed by the
// first include line that names it; every other line gets the same file, so
// an include cycle ends there. One mutex guards the lists, held only to look
// up or add an entry; a file itself belongs to its task until the pool is
// idle. The claim order depends on thread timing and is undone by
// put_in_deck_order.
//
// From ParseOptions::before, a file is taken over when its text is the same:
// that alone makes its tree (parse/file_parser.h). Nothing else is taken over.
// Where its include lines lead is worked out again, for this depends on other
// files: one can have come or gone, an override can name another section, and
// another file can set the folders of `.option search`.
#include <algorithm>
#include <atomic>
#include <deque>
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
#include "deck/file_read.h"
#include "deck/file_stamp.h"
#include "deck/include_lines.h"
#include "deck/lib_file.h"
#include "deck/paths.h"
#include "deck/same_deck.h"
#include "deck/task_pool.h"
#include "parse/file_parser.h"
#include "spice/parser.h"
#include "text/chars.h"
#include "text/decode.h"

namespace spice {

namespace {

using std::string_view;

// An include line that has not found its file so far
struct WaitingLine {
    LoadedFile* file = nullptr; // the line is in it
    std::size_t line = 0;       // in LoadedFile::includes
    std::string file_name;      // as the line writes it
    std::string section;

    LoadedInclude& to() const { return file->includes[line]; }
};

// A library file, for all the sections that are loaded from it: one look at the
// disk tells whether it has changed, and its text is read once, for the first
// section that needs it
struct Library {
    std::once_flag stamped, was_read;
    FileStamp stamp;               // from before the text
    std::unique_ptr<LibFile> file; // null when it cannot be read: see `error`
    std::string error;
};

// A file by its name (FileRead::name) and its section
using FileKey = std::pair<std::string, std::string>;

// A file of ParseOptions::before, and how it was read
struct Earlier {
    std::shared_ptr<const SourceFile> file; // null: there is none
    std::shared_ptr<const FileRead> read;   // null: a top file that could not be read
};

unsigned thread_count(const ParseOptions& options) {
    if (options.threads != 0) return options.threads;
    unsigned processors = std::thread::hardware_concurrency();
    return processors == 0 ? 1 : processors;
}

// Of two files that are read in the same way: then the parser makes the same of
// both
bool has_same_text(const SourceFile& a, const SourceFile& b) {
    return a.first_line == b.first_line &&
           static_cast<const DecodedText&>(a) == static_cast<const DecodedText&>(b);
}

// Of two top files that cannot be read: the error is all that they have
bool has_same_error(const SourceFile& a, const SourceFile& b) {
    return a.root.diagnostics.front().message == b.root.diagnostics.front().message;
}

// False: there is no text, and `failure` says why
bool take_text(SuppliedText from, SourceFile& file, FileRead& read, ReadFailure& failure) {
    failure.reason = std::move(from.error);
    if (!failure.reason.empty()) return false;
    static_cast<DecodedText&>(file) = std::move(from.text);
    read.notes = std::move(from.notes);
    return true;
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
    // `only_compares`: a file that is not in ParseOptions::before is not parsed. Then the deck has
    // not all files, and `found_other` says so
    Loader(const std::vector<TopFile>& tops, const ParseOptions& options,
           bool only_compares = false);

    Deck load();
    bool found_other() const { return found_other_; }

  private:
    // --- the files of the deck
    // `is_new` when this call claimed the file, and the caller then starts it
    LoadedFile& claim(const std::string& path, const std::string& section, bool is_top,
                      bool& is_new);
    void start(LoadedFile& file);
    // The file of an include line, which is loaded now
    LoadedFile* included(const std::string& path, const std::string& section);

    // --- one file, on the thread of its task
    void load(LoadedFile& file);
    bool load_source(LoadedFile& file, ReadFailure& failure);
    std::shared_ptr<SourceFile> without_text(const LoadedFile& file) const;
    Earlier earlier(const std::string& name, const SourceFile& now) const;
    // The text that the file `path` has on the disk: all of it, or the section
    bool read_whole(const std::string& path, SourceFile& now, FileRead& read,
                    ReadFailure& failure) const;
    static bool read_section(Library& library, const std::string& path, SourceFile& now,
                             ReadFailure& failure);
    Library& library_at(const std::string& name, const std::string& path);
    // Finds the file that an include line of `file` names
    void follow(LoadedFile& file, const Include& line);

    // --- `.lib` overrides and `.option search`
    std::string overridden_section(const std::string& file_name, std::string section);
    void search_includes();
    std::vector<std::string> search_folders() const;
    bool find_in_search_folders(const std::vector<std::string>& folders,
                                const std::string& file_name, IncludePath& where) const;

    const std::vector<TopFile>& tops_;
    const ParseOptions& options_;
    const bool only_compares_;
    std::atomic<bool> found_other_{false};
    const StandIns stand_ins_;
    const HasFile has_file_;
    // Where a relative include is looked for after the including file's
    // folder: the folders of the top files, then the working folder
    std::vector<std::string> roots_;
    std::map<FileKey, Earlier> before_;
    FileNames names_;

    std::mutex mutex_;             // guards every member below
    std::deque<LoadedFile> files_; // (not a vector: they must stay where they are)
    std::map<FileKey, LoadedFile*> claimed_;
    std::vector<LoadedFile*> top_files_;
    // Includes not found so far, waiting for the folders of `.option search`
    std::vector<WaitingLine> waiting_;
    std::map<std::string, std::unique_ptr<Library>> libraries_; // by FileRead::name
    std::vector<bool> override_matched_;

    TaskPool pool_; // the last member: its threads stop first
};

Loader::Loader(const std::vector<TopFile>& tops, const ParseOptions& options, bool only_compares)
    : tops_(tops), options_(options), only_compares_(only_compares), stand_ins_(options.stand_ins),
      has_file_([this](const std::string& path) { return file_exists(stand_ins_.file_for(path)); }),
      override_matched_(options.lib_overrides.size(), false), pool_(thread_count(options)) {
    for (const TopFile& top : tops) {
        std::string folder = folder_of(top.path);
        if (std::find(roots_.begin(), roots_.end(), folder) == roots_.end()) {
            roots_.push_back(folder);
        }
    }
    std::error_code no_working_folder;
    std::string working_folder = std::filesystem::current_path(no_working_folder).string();
    if (!no_working_folder) roots_.push_back(working_folder);

    if (options.before == nullptr) return;
    const Deck& before = *options.before;
    for (std::size_t k = 0; k < before.files.size(); ++k) {
        const SourceFile& file = *before.files[k];
        const FileRead* read = before.reads[k].get();
        before_.emplace(FileKey(read == nullptr ? names_.of(file.path) : read->name, file.section),
                        Earlier{before.files[k], before.reads[k]});
    }
}

Deck Loader::load() {
    // Claimed before any task runs, so a top file that another file includes is
    // read as a top file under the path given
    std::vector<LoadedFile*> to_load;
    for (const TopFile& top : tops_) {
        bool is_new = false;
        top_files_.push_back(&claim(top.path, top.section, true, is_new));
        if (is_new) to_load.push_back(top_files_.back()); // not new: given twice
    }
    for (LoadedFile* top : to_load) start(*top);
    pool_.wait();
    search_includes();
    Deck deck = put_in_deck_order(top_files_);
    deck.lib_override_matched = std::move(override_matched_);
    return deck;
}

// --------------------------------------------------- the files of the deck

LoadedFile& Loader::claim(const std::string& path, const std::string& section, bool is_top,
                          bool& is_new) {
    FileKey key(names_.of(path), section);
    std::lock_guard<std::mutex> lock(mutex_);
    const auto claimed = claimed_.try_emplace(std::move(key), nullptr);
    is_new = claimed.second;
    LoadedFile*& file = claimed.first->second;
    if (is_new) {
        file = &files_.emplace_back();
        file->name = claimed.first->first.first;
        file->path = path;
        file->section = section;
        file->is_top = is_top;
    }
    return *file;
}

void Loader::start(LoadedFile& file) {
    pool_.run([this, &file] { load(file); });
}

LoadedFile* Loader::included(const std::string& path, const std::string& section) {
    bool is_new = false;
    LoadedFile& file = claim(path, section, false, is_new);
    if (is_new) start(file);
    return &file;
}

// --------------------------------------------------------------- one file

void Loader::load(LoadedFile& file) {
    ReadFailure failure;
    if (load_source(file, failure)) return;
    file.failure = std::move(failure);
    if (!file.is_top) return;
    // It keeps its place in the deck, with the error
    file.parsed = without_text(file);
    file.parsed->root.diagnostics.push_back(file.error(file.path));
    const Earlier before = earlier(file.name, *file.parsed);
    if (before.file == nullptr || before.read != nullptr) return;
    if (!has_same_error(*before.file, *file.parsed)) return;
    file.parsed = nullptr;
    file.kept = before.file;
}

// The file is taken over from ParseOptions::before when its text is the same,
// else it is parsed. The text is read to see that, unless the stamp of the file
// proves that nobody has written it since.
bool Loader::load_source(LoadedFile& file, ReadFailure& failure) {
    const bool is_whole = file.section.empty();
    const std::string& path = stand_ins_.file_for(file.path); // of the file with the text
    // (a top file can be a pipe, too)
    if (!(file.is_top && is_whole) && !is_regular_file(path, failure.reason)) return false;

    const std::shared_ptr<SourceFile> now = without_text(file);
    const auto read = std::make_shared<FileRead>();
    read->name = file.name;
    const Earlier before = earlier(file.name, *now);
    const auto take_over = [&](const std::shared_ptr<const FileRead>& how) {
        file.kept = before.file;
        file.read = how;
        for_each_include(file.kept->root, [&](const Include& line) { follow(file, line); });
        return true;
    };

    SuppliedText given;
    if (is_whole && options_.supply && options_.supply(file.path, given)) {
        if (!take_text(std::move(given), *now, *read, failure)) return false;
    } else {
        Library* const library = is_whole ? nullptr : &library_at(file.name, path);
        read->stamp = is_whole ? FileStamp::of(path) : library->stamp;
        // (one that is not there, as before, was made after that look at the disk)
        if (before.read != nullptr && read->stamp.is_there &&
            before.read->stamp.changed(read->stamp) == Changed::No) {
            return take_over(before.read);
        }
        if (!(is_whole ? read_whole(path, *now, *read, failure)
                       : read_section(*library, path, *now, failure))) {
            return false;
        }
    }
    if (before.read != nullptr && has_same_text(*before.file, *now)) return take_over(read);
    if (only_compares_) {
        found_other_ = true;
        return false;
    }
    file.parsed = now;
    file.read = read;
    parse_file(*now, [&](const Include& line) { follow(file, line); });
    return true;
}

std::shared_ptr<SourceFile> Loader::without_text(const LoadedFile& file) const {
    auto source = std::make_shared<SourceFile>();
    source->path = file.path;
    source->section = file.section;
    source->is_top = file.is_top;
    // Only a top file that is a whole file has a title line
    if (file.is_top && file.section.empty()) source->title_line = options_.title_line;
    return source;
}

// The file of ParseOptions::before that was read in the same way as `now` is
Earlier Loader::earlier(const std::string& name, const SourceFile& now) const {
    const auto found = before_.find({name, now.section});
    if (found == before_.end() || found->second.file->is_top != now.is_top ||
        found->second.file->title_line != now.title_line) {
        return Earlier{};
    }
    return found->second;
}

bool Loader::read_whole(const std::string& path, SourceFile& now, FileRead& read,
                        ReadFailure& failure) const {
    SuppliedText text;
    if (!options_.reader || !options_.reader(path, text)) {
        std::string bytes;
        if (read_file(path, bytes, text.error)) text.text = decode_text(std::move(bytes));
    }
    return take_text(std::move(text), now, read, failure);
}

// Lines are counted in the file, and only what is inside the section is
// reported
bool Loader::read_section(Library& library, const std::string& path, SourceFile& now,
                          ReadFailure& failure) {
    std::call_once(library.was_read, [&] {
        std::string bytes;
        if (read_file(path, bytes, library.error)) {
            library.file = std::make_unique<LibFile>(decode_bytes(std::move(bytes)));
        }
    });
    if (library.file == nullptr) {
        failure.reason = library.error;
        return false;
    }
    const DecodedText& all = library.file->text();
    now.is_binary = all.is_binary;
    if (now.is_binary) return true; // (the section can be in it)
    std::string text;
    std::uint32_t lines_before = 0;
    if (!library.file->section(now.section, text, lines_before)) {
        failure.no_section = true;
        return false;
    }
    now.first_line = lines_before + 1;
    const std::uint32_t last_line = now.first_line + count_lines(text);

    auto inside = [&](const std::vector<std::uint32_t>& lines) {
        const auto first = std::lower_bound(lines.begin(), lines.end(), now.first_line);
        return std::vector<std::uint32_t>(first, std::upper_bound(first, lines.end(), last_line));
    };
    now.lone_cr = inside(all.lone_cr);
    now.semicolon = inside(all.semicolon);
    blank_section_lines(text);
    if (all.first_non_utf8 != 0) {
        std::size_t at = find_raw_byte(text);
        if (at != std::string::npos) {
            now.first_non_utf8 = now.first_line + count_lines(string_view(text).substr(0, at));
        }
    }
    now.text = join_continued_lines(std::move(text), now.joins);
    return true;
}

Library& Loader::library_at(const std::string& name, const std::string& path) {
    Library* library = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::unique_ptr<Library>& entry = libraries_[name];
        if (!entry) entry = std::make_unique<Library>();
        library = entry.get();
    }
    std::call_once(library->stamped, [&] { library->stamp = FileStamp::of(path); });
    return *library;
}

void Loader::follow(LoadedFile& file, const Include& line) {
    const string_view text = file.source().text;
    std::string file_name(text_of(text, line.file));
    std::string section;
    if (line.section.is_set()) { // an override can choose another one
        section = overridden_section(file_name, ascii_lower(text_of(text, line.section)));
    }
    LoadedInclude& to = file.includes.emplace_back();
    if (find_include(roots_, folder_of(file.path), file_name, to.where, has_file_)) {
        to.file = included(to.where.path, section);
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    waiting_.push_back({&file, file.includes.size() - 1, std::move(file_name), std::move(section)});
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
        std::vector<WaitingLine> waiting;
        waiting.swap(waiting_);
        const std::vector<std::string> folders = search_folders();
        std::vector<WaitingLine> found;
        for (WaitingLine& line : waiting) {
            bool here = find_in_search_folders(folders, line.file_name, line.to().where);
            (here ? found : waiting_).push_back(std::move(line));
        }
        // The files found now can set more folders: the others wait
        if (found.empty()) found.swap(waiting_);
        for (const WaitingLine& line : found) {
            line.to().file = included(line.to().where.path, line.section);
        }
        pool_.wait();
    }
}

// The `.option search` folders of the files parsed so far, in deck order:
// HSPICE takes the first that has the file, and an item counts in any file
// and in a subckt. No task runs during this call, so there is no lock.
std::vector<std::string> Loader::search_folders() const {
    struct Open {
        const Scope* scope;
        const LoadedFile* file;
        std::size_t next = 0; // the record to read next
    };
    std::vector<std::string> folders;
    // The files opened so far, each with the number of its include lines that
    // were read
    std::unordered_map<const LoadedFile*, std::size_t> lines;
    // The open files and bodies: a list, not the call stack, as a chain of
    // includes can be very long
    std::vector<Open> open;
    const auto open_file = [&](const LoadedFile* file) {
        if (file == nullptr || file->failure || !lines.emplace(file, 0).second) return;
        open.push_back({&file->source().root, file});
    };
    for (const LoadedFile* top : top_files_) {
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
                const string_view text = file->source().text;
                if (equals_ignore_case(text_of(text, option.name), "search") &&
                    option.value.is_expr()) {
                    folders.emplace_back(text_of(text, option.value.text()));
                }
            } else if (record.kind == RecordKind::Subckt) {
                open.push_back({&scope->subckts[record.index].body, file});
            } else if (record.kind == RecordKind::Include) {
                open_file(file->includes[lines[file]++].file);
            }
        }
    }
    return folders;
}

// The first of `folders` that has the file; false when none has it
bool Loader::find_in_search_folders(const std::vector<std::string>& folders,
                                    const std::string& file_name, IncludePath& where) const {
    for (const std::string& folder : folders) {
        for (const std::string& root : roots_) {
            if (find_in_folder(join_path(root, folder), file_name, where, has_file_)) return true;
        }
    }
    return false;
}

} // namespace

Deck parse_top_files(const std::vector<TopFile>& tops, const ParseOptions& options) {
    Loader loader(tops, options);
    return loader.load();
}

Changed changed(const std::vector<TopFile>& tops, const ParseOptions& options) {
    Loader loader(tops, options, true);
    const Deck now = loader.load();
    return loader.found_other() ? Changed::Yes : changed(*options.before, now);
}

Deck parse_deck(const std::vector<std::string>& paths, const ParseOptions& options) {
    std::vector<TopFile> tops;
    for (const std::string& path : paths) tops.push_back({path, ""});
    return parse_top_files(tops, options);
}

} // namespace spice
