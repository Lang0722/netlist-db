// The helpers of the tests of the tools for an agent (src/agent): a netlist, and the answers of the
// tools about it.
#pragma once

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "agent/tools.h"
#include "test_kit.h"

namespace agent_kit {

using namespace test_kit;
using Texts = std::vector<std::string>;

inline std::string example() { return repo("editors/workbench/circuit/example/ldo.sp"); }
inline std::string example_listing() { return repo("editors/workbench/circuit/example/ldo.lis"); }
// A netlist as Virtuoso writes it
inline std::string virtuoso() { return repo("editors/workbench/agent/test/virtuoso.sp"); }

// An agent that works in the folder of a netlist
class Desk {
  public:
    // `listing`: of a simulation, whose operating point is shown
    explicit Desk(const std::string& file, const std::string& listing = "")
        : folder(std::filesystem::path(file).parent_path().string()) {
        spice::query::LoadOptions options;
        options.path = file;
        std::string fault;
        netlist_ = spice::agent::Netlist::load(options, {}, fault);
        EXPECT_NE(netlist_, nullptr) << fault;
        if (!listing.empty()) netlist_->navigator().results(listing);
    }

    std::string folder; // where it works
    std::string level;  // the path of the one that is open in the window

    spice::agent::Netlist& netlist() { return *netlist_; }
    spice::agent::Bench bench() { return {*netlist_, folder, level}; }

    // The answer of the tool `circuit_NAME`. `given`: its arguments, as JSON
    spice::agent::Answer ask(const std::string& name, const std::string& given) {
        const spice::agent::Tool* tool = spice::agent::tool_named("circuit_" + name);
        if (tool == nullptr) return {"there is no tool " + name, true};
        spice::agent::Bench bench = this->bench();
        return spice::agent::call(*tool, bench, json_of(given));
    }
    std::string say(const std::string& name, const std::string& given = "{}") {
        const spice::agent::Answer answer = ask(name, given);
        EXPECT_FALSE(answer.is_error) << name << " " << given << ": " << answer.text;
        return answer.text;
    }
    // What is wrong with this call
    std::string refuse(const std::string& name, const std::string& given = "{}") {
        const spice::agent::Answer answer = ask(name, given);
        EXPECT_TRUE(answer.is_error) << name << " " << given << ": " << answer.text;
        return answer.text;
    }

  private:
    std::unique_ptr<spice::agent::Netlist> netlist_;
};

// A netlist that a test writes: `text` behind a title, with the files `more` beside it
struct Written {
    explicit Written(const std::string& text, const Files& more = {}) {
        for (const auto& file : more) folder.write(file.first, file.second);
        path = folder.write("deck.sp", "* test\n" + text).string();
    }
    TempFolder folder;
    std::string path;
};

// A name without a number in it, another one for each `k`: names that are not alike
inline std::string word(int k) {
    std::string name;
    for (; k >= 0; k = k / 26 - 1) name.insert(name.begin(), static_cast<char>('a' + k % 26));
    return name;
}

// `make` of each number below `n` and the next one, a line each
template <class F>
std::string many(int n, const F& make) {
    std::string text;
    for (int k = 0; k < n; ++k) text += make(std::to_string(k), std::to_string(k + 1)) + "\n";
    return text;
}

// Those of `parts` that are not in `text`, with the text, so that a failure shows it
inline Texts missing_in(const std::string& text, const Texts& parts) {
    Texts missing;
    for (const std::string& part : parts) {
        if (!contains(text, part)) missing.push_back(part);
    }
    if (!missing.empty()) missing.push_back("in: " + text);
    return missing;
}
#define EXPECT_PARTS(text, ...) EXPECT_EQ(missing_in(text, Texts{__VA_ARGS__}), Texts{})

} // namespace agent_kit
