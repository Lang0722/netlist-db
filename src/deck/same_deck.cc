#include "deck/same_deck.h"

#include <algorithm>
#include <cstddef>

#include "deck/file_read.h"

namespace spice {

namespace {

// (the place of the error is that of its line)
bool leads_alike(const IncludeResult& a, const IncludeResult& b) {
    return a.file == b.file && a.path == b.path && a.section == b.section &&
           a.error.kind == b.error.kind && a.error.message == b.error.message;
}

} // namespace

Changed changed(const Deck& was, const Deck& now) {
    if (was.files != now.files || was.top_files != now.top_files ||
        was.lib_override_matched != now.lib_override_matched ||
        !std::equal(was.includes.begin(), was.includes.end(), now.includes.begin(),
                    now.includes.end(), leads_alike)) {
        return Changed::Yes;
    }
    Changed all = Changed::No;
    for (std::size_t k = 0; k < was.files.size(); ++k) {
        const FileRead *a = was.reads[k].get(), *b = now.reads[k].get();
        if (a == b || a->notes == b->notes) continue;
        // (the text for the parser is the same: that of the file can have changed)
        all = std::max(all, a->stamp.changed(b->stamp));
    }
    return all;
}

} // namespace spice
