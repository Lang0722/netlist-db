// Files and their paths: where an included file is looked for, and the
// bytes of a file.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace spice {

// The folder of the file `path`: where its includes are looked for first.
std::string folder_of(const std::string& path);

// The last part of `path` (its file name) in lower case, or "" when the
// path has none (`..`, `/`).
std::string file_name_lowercase(const std::string& path);

bool file_exists(const std::string& path);

// The path of the file `name` in `folder`. An absolute name stays as it is.
std::string join_path(const std::string& folder, const std::string& name);

// The name `file_name` as it is found in `folder`: a Windows path
// (`.\models\nmos.sp`) that is not found as written is also tried with `/`.
std::string name_in(const std::string& folder, const std::string& file_name);

// Where an include line finds its file
struct IncludePath {
    std::string path;
    // True: the file is in the folder of the file that includes it (also
    // when it is found nowhere: its error then names that path). `path` is
    // that folder and `name`.
    bool in_including_folder = true;
    std::string name;
};

// The path of an included file: in `folder`, the folder of the file that
// includes it, else in the first of `roots` that has it, else in `folder`.
//
// HSPICE looks in the folder of the file and then in its working folder.
// Here the folders of the top files stand first for the working folder, so
// the result does not depend on where this program runs. The name is read
// as written: as in HSPICE, a `$name` in it is not an environment variable
// and `~` is not the home folder.
IncludePath include_path(const std::vector<std::string>& roots, const std::string& folder,
                         const std::string& file_name);

// A name for the file `path` that does not depend on how its folder is
// spelled: the folder with its `..` and links resolved, and the file name.
// `sub/../a.sp` and `a.sp` give the same result. "" when the folder is not
// found.
std::string canonical_path(const std::string& path);

// Whether `path` is a regular file. An include line must name one: a
// device or a FIFO can give text with no end, or no text. False with the
// reason in `error` when it is not one.
bool is_regular_file(const std::string& path, std::string& error);

// The message of the system for the error `code`, with the number of the
// error: `No such file or directory (os error 2)`
std::string system_error(int code);

// Reads the file `path` into `bytes`. False with the reason in `error`
// when the file cannot be read.
bool read_file(const std::string& path, std::string& bytes, std::string& error);

} // namespace spice
