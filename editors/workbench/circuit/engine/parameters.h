// The parameters of an instance: they tell what a formula is on one of its lines, `w='2*wn'`. The circuit has the numbers of its
// devices, but of an X line only what is written there, and in a PDK each transistor is one.
#pragma once

#include <deque>
#include <string_view>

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

    // Not `ok`: it is no formula (`model=fast`), or a name in it is not known
    spice::EvalResult value(const spice::ElementLine& line, const spice::Value& written);
    spice::EvalResult own(std::string_view name); // a parameter of the instance itself

  private:
    const spice::ParamScope& here();

    const spice::query::Session& session_;
    const spice::Circuit& circuit_;
    const Place& at_;
    std::deque<spice::LevelScope> levels_; // each one reads those above it
    const spice::ParamScope* here_ = nullptr; // null: nobody has asked yet
};

} // namespace view
