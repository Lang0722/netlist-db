// The answers of the tools, one function each (the table of the tools is in tools.cc). False:
// `text` says what is wrong.
#pragma once

#include <string>

#include "agent/tools.h"

namespace spice::agent {

// ---- what is there
bool overview(Bench& bench, const Given& given, std::string& text);
bool level(Bench& bench, const Given& given, std::string& text);
bool find(Bench& bench, const Given& given, std::string& text);
bool text_of_cell(Bench& bench, const Given& given, std::string& text);
// ---- what is connected to what
bool net(Bench& bench, const Given& given, std::string& text);
bool trace(Bench& bench, const Given& given, std::string& text);
// ---- the devices, and where their values come from
bool devices(Bench& bench, const Given& given, std::string& text);
bool values(Bench& bench, const Given& given, std::string& text);
// ---- what looks like a mistake, and what is different
bool checks(Bench& bench, const Given& given, std::string& text);
bool compare(Bench& bench, const Given& given, std::string& text);
// ---- a cell as a netlist of its own
bool save_cell(Bench& bench, const Given& given, std::string& text);

} // namespace spice::agent
