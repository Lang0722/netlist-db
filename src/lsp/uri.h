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

// `path` without its `.` and `..` parts, by its text alone: links are not
// followed, so a file under a linked folder keeps the name that the editor
// has for it. The server answers with these names, and compares files by
// their `real_path` (deck/paths.h).
std::string normal(const std::string& path);

} // namespace spice::lsp
