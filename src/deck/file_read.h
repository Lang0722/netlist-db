// How a file of a deck was read: what the loader has to know to take the file over when it reads
// the deck again (ParseOptions::before).
#pragma once

#include <memory>
#include <string>

#include "deck/file_stamp.h"

namespace spice {

struct FileRead {
    std::string name; // FileNames::of its path
    // From before the file was read. A text that the caller gave has none: it is compared each time
    FileStamp stamp;
    std::shared_ptr<const void> notes; // of ParseOptions::reader
};

} // namespace spice
