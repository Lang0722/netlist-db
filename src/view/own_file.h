// A file that the workbench has written. Its first line tells so, with a digest of all that comes
// behind it: one that somebody has changed since, or that is another file, is never replaced.
#pragma once

#include <string>

namespace spice::view {

// Has the workbench written it, and nobody changed it since?
bool is_own_file(const std::string& path);
// Writes it at once: whoever reads the file has the old text or the new one. The folder is made if
// it is not there. `about`: what the first line tells about it. The answer: why it cannot be
// written, or ""
std::string write_own_file(const std::string& path, const std::string& about,
                           const std::string& text);

} // namespace spice::view
