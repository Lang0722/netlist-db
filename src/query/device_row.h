// One device of the flat circuit as a row of the answer `devices`, with its values computed.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "query/answers.h"
#include "spice/circuit.h"

namespace spice::query {

// The device `number` (device_at) of the cell of `at`
DeviceRow device_row(const Circuit& circuit, const Instance& at, std::size_t number);

// Says that values of devices can be missing, where the circuit has problems; else empty
std::vector<std::string> value_caveats(const Circuit& circuit);

} // namespace spice::query
