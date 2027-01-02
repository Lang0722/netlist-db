// The names of files in the lines of a netlist. Lines that go into a file in another folder need
// them with their full paths.
#pragma once

#include <cstddef>
#include <functional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_set>

namespace spice::view {

// The first word of what stands behind a command: `.include 'a b.sp'`, `.hdl amp.va`
std::string_view name_behind(std::string_view text);
bool is_there(const std::string& path);
// (HSPICE reads `$` and `~` as they are written, deck `pf_dollar_dir`; another simulator may not)
bool is_full_path(std::string_view path);

class NamedFiles {
  public:
    // `home`: the folder of the netlist, where the simulator runs; `has_search`: it looks in other
    // folders, too (`.option search`); `usual`: a path in its usual form
    NamedFiles(std::string home, bool has_search,
               std::function<std::string(const std::string&)> usual)
        : home_(std::move(home)), has_search_(has_search), usual_(std::move(usual)) {}

    // The lines in `text` from its byte `from` on are those of a file in `folder`: the names in
    // them (`.hdl 'amp.va'`, `pwlfile='in.txt'`) become full paths. `known`: the same lines as the
    // parser has them; what is encrypted is blank there
    void complete(std::string& text, std::size_t from, std::string_view known,
                  const std::string& folder);
    // How a line names a file that is not here, `path` in full. The simulator has it perhaps: on
    // its machine, or in the folders where it looks for the name as it is written
    std::string not_here(std::string_view written, const std::string& path);
    // For a file in `folder` that stays as it is: all names in its text, or the one of an
    // `.include` line
    void look_at(std::string_view text, const std::string& folder);
    void look_at_name(std::string_view name, const std::string& folder, bool is_module = false);

    const std::set<std::string>& missing() const { return missing_; } // those that are not here
    const std::unordered_set<std::string>& modules() const {
        return modules_;
    } // that the files in Verilog-A define, in small letters
    // The simulator has to look in the folder of the netlist, too: a name that stays as it is
    // counts from there
    bool count_from_home() const { return count_from_home_; }

  private:
    struct Name;
    enum class Kind;

    static Kind kind_of(std::string_view before);
    static Name name_at(std::string_view text);
    template <class F>
    static void for_each_name(std::string_view text, std::string_view known, const F& f);
    std::string in_full(Name& name, Kind kind, const std::string& folder);
    std::string_view path_in(std::string_view name, const std::string& folder) const;
    std::string find_in(const std::string& folder, const std::string& name, bool is_module) const;
    std::string find(const std::string& folder, const std::string& name, bool is_module) const;
    void add_modules(const std::string& path);

    std::string home_;
    bool has_search_;
    std::function<std::string(const std::string&)> usual_;
    std::set<std::string> missing_;
    std::unordered_set<std::string> modules_;
    bool count_from_home_ = false;
};

} // namespace spice::view
