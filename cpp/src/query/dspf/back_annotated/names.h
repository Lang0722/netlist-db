// The names of a back-annotated DSPF below its scope (`.option
// sim_dspf`): each `*|NET` name that is no net of the definition of the
// scope, and each `*|I` record, found through the X lines of the scope
// (paths/below.h), and the reasons of the names that do not resolve
// (`NameFit`). The rules are in files.h.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "query/dspf/fit.h"
#include "query/dspf/format/syntax.h"
#include "query/model.h"
#include "query/paths/below.h"

namespace spice::query::dspf {

// Resolves the names of a back-annotated file below the instance of its
// scope: every block first, in order (`block`), then each `*|I` record as
// the file is read (`record`). Only the counts and the first names of
// each reason are kept.
class Resolver {
  public:
    // A resolver below the instance `scope`, for a file with the header
    // characters `chars`
    Resolver(const Database& db, BindScope scope, Chars chars);

    // The block `index` of the file, named `name`, whose net key is `key`
    // (`kNoKey` when the deck does not have the name): nothing when it is
    // a net of the scope, else a path below the scope.
    void block(std::uint32_t index, std::string_view name, std::uint32_t key);
    // The `*|I` record of the pin `pin` of the instance path `instance`,
    // as written, in the block `block` named `net`. A path that names no
    // element marks the block as not expanded.
    void record(std::uint32_t block, std::string_view net, std::string_view instance,
                std::string_view pin);
    // What the names resolved to, once the file is read
    NameFit finish();

  private:
    bool without_letter(std::string_view instance, const BelowMiss& miss,
                        std::string_view& read);
    std::string pin_problem(const BelowElement& found, std::string_view pin) const;
    std::string place(std::uint32_t at) const;
    std::string miss_text(std::string_view written, const BelowMiss& miss) const;

    const Database& db_;
    DefId def_; // the definition of the scope
    PathsBelow tree_;
    Chars chars_;
    NameFit fit_;
};

} // namespace spice::query::dspf
