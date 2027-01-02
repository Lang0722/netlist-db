// What a call of a tool is about: the netlist that is open, where the person is in it, and where
// the agent works.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "query/json_value.h"
#include "query/session.h"
#include "view/name_reader.h"
#include "view/navigator.h"

namespace spice::agent {

using query::Value;

// A loaded netlist, with what answers about it
class Netlist {
  public:
    // null: `fault` says why it cannot be read
    static std::unique_ptr<Netlist> load(query::LoadOptions options, std::string& fault);
    // The one in another file, read in the same way
    std::unique_ptr<Netlist> other(const std::string& file, std::string& fault) const;
    // This one with other texts in place of its files
    std::unique_ptr<Netlist> with_texts(std::vector<StandIn> texts, std::string& fault) const;
    // Reads its files again, and tells whether they have changed. All that is known about it stays
    // when they have not. False: `fault` says why it cannot be read now, and it is as it was
    bool read_again(Changed& files, std::string& fault);
    // Whether that would find something else, for whoever then reads them in another place
    Changed changed() const;

    const query::Session& session() const { return *session_; }
    view::Navigator& navigator() const { return *navigator_; }
    const std::string& file() const { return session_->options().path; }
    // For a netlist with files of this one (LoadOptions::before)
    const std::shared_ptr<const query::Parsed>& parsed() const { return parsed_; }

  private:
    Netlist() = default;
    // For a read of its files as they are now
    query::LoadOptions again() const;
    // From now on it is about `parsed`. False: `fault` says why not, and it is as it was
    bool take(std::shared_ptr<const query::Parsed> parsed, const query::LoadOptions& options,
              std::string& fault);
    // The files that `.option sim_dspf` names: they are read on first use, and not with the others
    Changed changed_wires() const;

    // The newest read of its files: the one of `session_`, or one that found the same later
    std::shared_ptr<const query::Parsed> parsed_;
    std::unique_ptr<query::Session> session_;
    std::unique_ptr<view::Navigator> navigator_;
};

// A file that the agent names from the folder where it works; `~/` is the home of the person
std::string whole_path(const std::string& folder, std::string_view file);

class Bench {
  public:
    // `folder`: where the agent works; files in it are named from there. `level`: the path of the
    // one that is open in the window; empty: the top level
    Bench(Netlist& netlist, std::string folder, std::string level)
        : netlist_(netlist), folder_(std::move(folder)), level_(std::move(level)) {}

    Netlist& netlist() { return netlist_; }
    view::Navigator& navigator() { return netlist_.navigator(); }
    const std::string& level() const { return level_; }
    const std::string& file() const { return netlist_.file(); }
    const std::string& folder() const { return folder_; }

    // ---- files
    std::string whole_path(std::string_view file) const { // of one that the agent names
        return agent::whole_path(folder_, file);
    }
    std::string file_name(const std::string& file) const; // as the agent is told it
    // `ldo.sp:60`, of an answer with `file` and `line`; without a file it is the netlist itself
    std::string place_of(const Value& one) const;
    std::string place(const std::string& file, std::uint64_t line) const;

    // ---- names
    // What `name` means: in the level `near`, or from the top. False: `fault` says that there is
    // none
    bool find(const std::string& name, const std::string& near, view::Named& found,
              std::string& fault);
    bool find_net(const std::string& name, const std::string& near, view::Named& found,
                  std::string& fault);
    // The path of the level that `name` means: an instance or a cell. null: the one that is open
    bool find_level(const std::string* name, std::string& path, std::string& fault);

  private:
    Netlist& netlist_;
    const std::string folder_;
    const std::string level_;
};

// An answer of the Navigator, which is a JSON text. False: it is an error, `fault`
bool read_answer(const std::string& json, Value& answer, std::string& fault);

// What a member of an answer holds; nothing, 0 or NaN when it is not there or is another thing
std::string text_of(const Value& value);
std::uint64_t number_of(const Value& value);
double real_of(const Value& value);
bool is_yes(const Value& value);

std::string path_of(const std::string& level, std::string_view name); // `X1.M3`
std::string level_name(const std::string& path); // `the top level` for an empty one

} // namespace spice::agent
