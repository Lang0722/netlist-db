// One device of the flat circuit as a row of the answer `devices`, with its values computed.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "spice/circuit.h"

namespace spice::query {

// Adds a value with this name, which is in lower case. Of a name given twice the last value counts.
void set_value(std::vector<DeviceValue>& values, DeviceValue value);
// One more number of the list `name` (is_list_name)
void add_to_list(std::vector<DeviceValue>& values, std::string_view name, double number);

// The device `number` (device_at) of the cell of `at`
DeviceRow device_row(const Circuit& circuit, const Instance& at, std::size_t number);

// Says that values of devices can be missing, where the circuit has problems; else empty
std::vector<std::string> value_caveats(const Circuit& circuit);

} // namespace spice::query
