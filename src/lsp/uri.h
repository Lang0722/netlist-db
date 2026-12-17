// `file:` URIs and the paths of files: the editor names a document by its
// URI, the parser by its path.
#pragma once

#include <string>
#include <string_view>

namespace spice::lsp {

// The path of a `file:` URI; false for another scheme
bool path_of_uri(std::string_view uri, std::string& path);

// The `file:` URI of `path`
std::string uri_of(const std::string& path);

// `path` in the form that names a file once: its canonical form (links
// followed), or `path` itself for a file that is not on the disk. The server
// compares files by this form, and answers with the names that the editor
// uses (`normal`).
std::string canonical(const std::string& path);

// `path` without its `.` and `..` parts, by its text alone: links are not
// followed, so a file under a linked folder keeps the name that the editor
// has for it.
std::string normal(const std::string& path);

// Whether `a` comes before `b`, part by part
bool path_before(const std::string& a, const std::string& b);

} // namespace spice::lsp
