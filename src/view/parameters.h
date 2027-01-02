// The parameters of an instance: they tell what a formula is on one of its lines, `w='2*wn'`. The
// circuit has the numbers of its devices, but of an X line only what is written there, and in a PDK
// each transistor is one.
#pragma once

#include <deque>
#include <string>
#include <string_view>
#include <vector>

#include "hier/instance.h"
#include "query/session.h"
#include "spice/circuit.h"

namespace spice::view {

struct Place;

class Parameters {
  public:
    // `at`, a place that was found, must outlive this
    Parameters(const query::Session& session, const Circuit& circuit, const Place& at)
        : session_(session), circuit_(circuit), at_(at) {}

    struct Value {
        std::string_view name, text; // as they are written
        // not `ok`: it is no formula (`model=fast`), or a name in it is not known
        EvalResult number;
        bool is_plain = false; // the text is this number
        // `alone` tells these two: at another temperature the number is another one, and in each
        // run of a Monte Carlo analysis (`agauss`) too: this is the nominal one
        bool is_warm = false, is_random = false;
    };
    // What the line of an instance in this level gives it. The instance reads each value in its own
    // scope, as HSPICE does (deck `ovr_scope_local`), but `m` belongs to the line
    std::vector<Value> given(const Call& call);
    // The same of this instance itself, and the defaults of its cell
    std::vector<Value> own();
    // The names of those that this level has, each once: of its line, of the defaults of its cell,
    // and of its `.param` lines (at the top level those of the file `first` are before the others)
    std::vector<std::string> names(const SourceFile* first);
    // What its line has to give it where it stands alone, below a top level with the same `.param`
    // lines: what it has there now, and what it, or an instance in it, reads from the levels around
    // it
    std::vector<Value> alone();
    // Does the cell take the same branches of its `.if` blocks there? A condition reads a name
    // before the branch sets it, and a line has only one value for both (`parhier=local`)
    bool keeps_branches(const std::vector<Value>& alone);

    // The top level, the levels around this one, and this one
    const InstancePath& path();

  private:
    const ParamScope& here() { return *path().back().scope; }
    std::vector<Value> own_line();
    std::vector<std::string> read_from_above();
    bool sets_itself(const std::string& name);
    std::string_view text_behind(std::string_view text, std::size_t count);

    const query::Session& session_;
    const Circuit& circuit_;
    const Place& at_;
    std::deque<LevelScope> levels_; // each one reads those above it
    InstancePath path_;             // empty: nobody has asked yet
};

} // namespace spice::view
