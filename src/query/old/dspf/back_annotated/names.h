// The names of a back-annotated DSPF below its scope: each `*|NET` name that
// is no net of the scope's definition, and each `*|I` record, found through
// the X lines (paths/below.h). Rules measured on HSPICE: golden/NOTES.md,
// "DSPF" (kit `dspf_hier`).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "query/old/dspf/fit.h"
#include "dspf/format/syntax.h"
#include "query/old/model.h"
#include "query/old/paths/below.h"

namespace spice::query::old::dspf {

// Every block first, in order, then each `*|I` record as the file is read.
// Only the counts and the first names of each reason are kept.
class Resolver {
  public:
    Resolver(const Database& db, BindScope scope, Chars chars);

    // `key` is kNoKey when the deck does not have the name. A net of the
    // scope as written stays that net; else the name is a path below.
    void block(std::uint32_t index, std::string_view name, std::uint32_t key);
    // A path that names no element marks the block as not expanded
    // (golden `hier_missing_instance`).
    void record(std::uint32_t block, std::string_view net, std::string_view instance,
                std::string_view pin);
    NameFit finish();

  private:
    bool without_letter(std::string_view instance, const BelowMiss& miss,
                        std::string_view& read);
    std::string pin_problem(const BelowElement& found, std::string_view pin) const;
    std::string place(std::uint32_t at) const;
    std::string miss_text(std::string_view written, const BelowMiss& miss) const;

    const Database& db_;
    DefId def_; // of the scope
    PathsBelow tree_;
    Chars chars_;
    NameFit fit_;
};

} // namespace spice::query::old::dspf
