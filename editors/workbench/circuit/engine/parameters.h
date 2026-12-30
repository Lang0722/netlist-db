// The parameters of an instance: they tell what a formula is on one of its lines, `w='2*wn'`. The circuit has the numbers of its
// devices, but of an X line only what is written there, and in a PDK each transistor is one.
#pragma once

#include <deque>
#include <string>
#include <string_view>
#include <vector>

#include "hier/instance.h"
#include "query/session.h"
#include "spice/circuit.h"

namespace view {

struct Place;

class Parameters {
  public:
    // `at`, a place that was found, must outlive this
    Parameters(const spice::query::Session& session, const spice::Circuit& circuit, const Place& at)
        : session_(session), circuit_(circuit), at_(at) {}

    struct Value {
        std::string_view name, text; // as they are written
        spice::EvalResult number;    // not `ok`: it is no formula (`model=fast`), or a name in it is not known
        bool is_plain = false;       // the text is this number
        bool is_warm = false;        // `alone` tells it: at another temperature the number is another one,
        bool is_random = false;      // and in each run of a Monte Carlo analysis (`agauss`): this is the nominal one
    };
    // What the line of an instance in this level gives it. The instance reads each value in its own scope, as HSPICE does (deck
    // `ovr_scope_local`), but `m` belongs to the line
    std::vector<Value> given(const spice::Call& call);
    // The same of this instance itself, and the defaults of its cell
    std::vector<Value> own();
    // What its line has to give it where it stands alone, below a top level with the same `.param` lines: what it has there now,
    // and what it, or an instance in it, reads from the levels around it
    std::vector<Value> alone();
    // Does the cell take the same branches of its `.if` blocks there? A condition reads a name before the branch sets it, and a line
    // has only one value for both (`parhier=local`)
    bool keeps_branches(const std::vector<Value>& alone);

    // The top level, the levels around this one, and this one
    const spice::InstancePath& path();

  private:
    const spice::ParamScope& here() { return *path().back().scope; }
    std::vector<Value> own_line();
    std::vector<std::string> read_from_above();
    bool sets_itself(const std::string& name);
    std::string_view text_behind(std::string_view text, std::size_t count);

    const spice::query::Session& session_;
    const spice::Circuit& circuit_;
    const Place& at_;
    std::deque<spice::LevelScope> levels_; // each one reads those above it
    spice::InstancePath path_; // empty: nobody has asked yet
};

} // namespace view
