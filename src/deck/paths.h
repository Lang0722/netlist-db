// Files and their paths: where an included file is looked for, and the bytes
// of a file.
#pragma once

#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace spice {

// Where the includes of the file `path` are looked for first
std::string folder_of(const std::string& path);

// The last part of a path as written: `deck.sp` of `/a/deck.sp`
std::string_view file_name(std::string_view path);

// An absolute `name` stays as it is
std::string join_path(const std::string& folder, const std::string& name);

bool file_exists(const std::string& path);

// Whether an include finds a file at this path
using HasFile = std::function<bool(const std::string& path)>;

// Where an include line finds its file
struct IncludePath {
    std::string path;
    // In the folder of the including file, also when found nowhere (the
    // error then names that path); `path` is that folder and `name`
    bool in_including_folder = true;
    std::string name;
};

// Looks for `file_name` in `folder` (of the including file), then in `roots`;
// false when none has it, and `where` is then its path in `folder`. HSPICE
// looks in the file's folder, then in its working folder: here the folders of
// the top files stand for the working folder, so the result does not depend on
// where this program runs. As in HSPICE, `$name` and `~` in the name are read
// as written (`pf_dollar_dir`).
bool find_include(const std::vector<std::string>& roots, const std::string& folder,
                  const std::string& file_name, IncludePath& where,
                  const HasFile& has_file = file_exists);

// Looks in `folder` alone, which is not that of the including file; false, and
// `where` as it was, when the file is not there
bool find_in_folder(const std::string& folder, const std::string& file_name, IncludePath& where,
                    const HasFile& has_file = file_exists);

// `path` with its links followed, which names a file once; `path` itself for a
// file that is not on the disk
std::string real_path(const std::string& path);

// One spelling of a path (`..` and links resolved), also of one that is not on
// the disk, or whose folder is not
std::string one_spelling(const std::string& path);

// The names of the files of a deck. A name does not depend on how the folder is
// spelled: `sub/../a.sp` and `a.sp` give the same. A file that is a link itself
// keeps its own name, as the files that it includes are looked for beside it.
// Any thread can ask.
class FileNames {
  public:
    std::string of(const std::string& path);

  private:
    std::mutex mutex_;
    // `one_spelling` of each folder, looked up once: a file can have thousands
    // of include lines
    std::unordered_map<std::string, std::string> folders_;
};

// An include line must name a regular file: a device or a FIFO can give text
// with no end, or none
bool is_regular_file(const std::string& path, std::string& error);

// What `errno` says: `No such file or directory`
std::string last_error();

// False with the reason in `error` when the file cannot be read
bool read_file(const std::string& path, std::string& bytes, std::string& error);

} // namespace spice
