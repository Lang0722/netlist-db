// Where the devices of a filter (device_filter.h) can be: the cells of a level and of all below it,
// each once for all its instances that are alike. A net of the level is followed into them through
// the ports, and a path is that of each instance, and not of the first one alone.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "query/devices_on.h"
#include "query/signals.h"
#include "spice/count.h"
#include "view/device_filter.h"
#include "view/navigator.h"
#include "view/pattern.h"

namespace spice::view {

// How the nets in a filter were read, each as it stands there or by its full name
struct FilterNets {
    // Those of the level, which were followed: what fits is on each one of these, and on none of
    // those
    std::vector<std::string> on, not_on;
    // Each cell was asked for a net that it calls so: the level has none with this name, or the
    // name has open letters
    std::vector<std::string> unknown, open;
};

// An instance, or several that are alike
struct Site {
    std::string path; // of the first one
    Count copies = 1;
    bool has_parts = false; // only these of its cell can fit, in order
    std::vector<std::uint32_t> parts;
    std::vector<std::uint32_t> others; // these cannot, in order
};

class DeviceSites {
  public:
    // `are_nets`: by condition, whether it is about a net. `is_by_instance`: each instance of the
    // listing by itself, as each has its own operating point
    DeviceSites(Navigator& in, const std::vector<Condition>& conditions,
                const std::vector<char>& are_nets, bool is_by_instance);

    // In the level `path`; `starts`, `cells`: as Navigator::starts_at and below tell them
    std::vector<Site> find(const std::string& path, const std::vector<Navigator::Below>& starts,
                           const std::vector<Navigator::Below>& cells, FilterNets& nets);
    // Of a condition: nothing in the sites breaks it
    bool holds(std::size_t condition) const { return holds_[condition] != 0; }

  private:
    using Spot = query::DevicesOn::Spot;
    // What is on some nets. `is_wanted`: a device must be on all of them; else it must not
    struct Walk {
        bool is_wanted = true;
        std::vector<std::string> pins; // by net: the name of the pin; empty: any
        std::unique_ptr<query::DevicesOn> on;
    };
    struct PathCondition {
        bool is_wanted = true;
        PatternFit fit;
    };
    // What an instance has of it. Two with the same state have the same devices in them that fit
    struct State {
        std::vector<std::optional<Spot>> spots; // by walk; none: nothing in it is on the nets
        std::vector<PatternFit> paths;
    };
    using Key = std::vector<std::uint32_t>;
    using Starts = std::vector<Navigator::Below>;

    // ---- the nets of the filter
    void read_nets(query::SignalQuestion& question, signal::Place scope, const std::string& path,
                   const std::string& rest, const std::vector<std::size_t>& named,
                   FilterNets& nets);
    bool find_net(query::SignalQuestion& question, signal::Place scope, const std::string& path,
                  const std::string& rest, const std::string& name, signal::Net& net) const;

    // ---- the instances
    std::vector<Site> all_sites(const Starts& starts, const Starts& cells) const;
    std::vector<Site> alike(const Starts& starts) const;
    void add_instances(Place& at, const State& state, std::vector<Site>& sites) const;
    // Each false: nothing can fit in there. `line`: the number of the call behind the devices
    bool start(const std::string& path, State& state) const;
    bool enter(const State& above, const std::string& path, const Call& call, std::uint32_t line,
               State& state) const;
    Key key_of(const State& state, CellId cell) const;
    // The numbers of the calls that can lead to something
    std::vector<std::uint32_t> blocks_in(const State& state, const Cell& cell) const;

    // ---- the devices of a cell, by their numbers. `cell`: the one that the Navigator has; its
    // lines have the same numbers as those of Spot::cell
    bool has_devices(const State& state, const Cell& cell, Site& site) const;
    std::vector<std::uint32_t> parts_on(const Walk& walk, const Spot& spot, const Cell& cell) const;
    bool has_pins(const Walk& walk, const Spot& spot, const Cell& cell, std::uint32_t line) const;

    Navigator& in_;
    const std::vector<Condition>& conditions_;
    const std::vector<char>& are_nets_;
    const bool is_by_instance_;
    std::vector<char> holds_; // by condition
    std::vector<PathCondition> paths_;
    // While `find` works. That of the nets on which a device must be is the first one
    std::vector<Walk> walks_;
    const signal::CellTables* tables_ = nullptr;
};

} // namespace spice::view
