// The names of files in the lines of a netlist. Lines that go into a file in another folder need them with their full paths.
#pragma once

#include <cstddef>
#include <functional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_set>

namespace view {

// The first word of what stands behind a command: `.include 'a b.sp'`, `.hdl amp.va`
std::string_view name_behind(std::string_view text);
bool is_there(const std::string& path);
// (HSPICE reads `$` and `~` as they are written, deck `pf_dollar_dir`; another simulator may not)
bool is_full_path(std::string_view path);

class NamedFiles {
  public:
    // `home`: the folder of the netlist, where the simulator runs; `usual`: a path in its usual form
    NamedFiles(std::string home, std::function<std::string(const std::string&)> usual) : home_(std::move(home)), usual_(std::move(usual)) {}

    // The lines in `text` from its byte `from` on are those of a file in `folder`: the names in them (`.hdl 'amp.va'`,
    // `pwlfile='in.txt'`) become full paths. `known`: the same lines as the parser has them; what is encrypted is blank there
    void complete(std::string& text, std::size_t from, std::string_view known, const std::string& folder);
    // For an `.hdl` line in a file that stays as it is
    void read_modules(const std::string& folder, const std::string& name) { add_modules(find(folder, name, true)); }

    const std::set<std::string>& missing() const { return missing_; } // those that are not there
    const std::unordered_set<std::string>& modules() const { return modules_; } // that the files in Verilog-A define, in small letters

  private:
    bool complete_name(std::string& text, std::size_t at, std::size_t end, const std::string& folder, bool is_module);
    std::string find(const std::string& folder, const std::string& name, bool is_module) const;
    void add_modules(const std::string& path);

    std::string home_;
    std::function<std::string(const std::string&)> usual_;
    std::set<std::string> missing_;
    std::unordered_set<std::string> modules_;
};

} // namespace view
