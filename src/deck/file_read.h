// How a file of a deck was read.
#pragma once

#include <memory>

namespace spice {

struct FileRead {
    std::shared_ptr<const void> notes; // of ParseOptions::reader
};

} // namespace spice
