// The operating point of a simulation: what HSPICE printed into its listing (`.lis`), at the places
// of the netlist.
//
// The listing numbers the instances (`2 xtb.xamp. amp`), and says `2:vbias_ca= 450.1000m` of a net
// and `2:mtail` of a device. A name has only its first 8 characters there, so two nets of one cell
// can have one name. Then the voltages between the pins of the devices, which the listing has as
// well, tell which net it is. Where nothing tells it, the net has no value here: a value that is
// not certain is never given.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "deck/file_stamp.h"
#include "view/navigator.h"

namespace spice::view {

class Results {
  public:
    using Number = std::uint32_t; // of an instance in the listing; 0: the top level
    static constexpr Number kNone = 0xFFFFFFFFu;

    explicit Results(Navigator& in) : in_(in), circuit_(in.circuit_) {}

    // Finds the operating points in the listing `file`, and opens the first one. False: there is
    // none, and `fault` says why
    bool read(const std::string& file, std::string& fault);
    bool open(std::size_t point, std::string& fault);
    // The points, which one is open, and how well it fits the netlist
    std::string summary() const;

    Number number_of(const Place& at) const; // kNone: the listing does not have this instance
    double volts(Number circuit, NodeId node) const {
        return volts_at(net_of(circuit, node));
    } // NaN: not known
    // How many instances the values of one are the sum of: the `m` of the X lines on its way
    double copies(Number circuit) const;

    // A part is a device or a call of a cell, counted as `for_each_part` goes through them. Writes
    // `"op": {...}`, if it has values
    void write_part(JsonWriter& out, Number circuit, std::size_t part, bool are_all) const;
    // The same values one by one: f(name, number). Before them the region, if it has one. False: it
    // has none
    using OnValue = std::function<void(std::string_view name, double x)>;
    bool values_of(Number circuit, std::size_t part, std::string& region, const OnValue& f) const;
    // The same of a block: `"op": {"into": [1e-6, ...], "shared": {"vdd": 1e-6}}`, the current into
    // each of its pins, and from the nets of all levels. The listing does not have them: they are
    // the sums of those of the devices in it
    void write_block(JsonWriter& out, Number circuit, const Call& call) const;
    // the instance itself; `share`: how much of it is meant
    void write_flow(JsonWriter& out, Number circuit, double share) const;
    std::size_t part_of(const Cell& cell, const ElementLine& line);
    // as the listing has it. NaN: not known
    double value(Number circuit, std::size_t part, std::string_view label) const;
    std::string_view region(Number circuit, std::size_t part) const; // `Saturation`; "": not known

    std::size_t size() const { return circuits_.size(); }
    const Cell* cell_of(Number circuit) const { return circuits_[circuit].cell; }
    std::string path_of(Number circuit) const; // as the netlist writes it
    // the inside of a transistor of a PDK, `X1 d g s b nch_mac`: the X line has its values
    bool is_in_device(Number circuit) const;

  private:
    // ---- the text
    struct Point {
        std::uint64_t from = 0, to = 0;
        std::size_t directory = 0; // in `directories_`
        unsigned run = 1;          // the runs after the first one are those of `.alter`
        double temperature = NAN, time = 0;
        std::string sweep, title;
        bool has_devices = false;
    };
    struct Directory { // the instances from number 1 on
        std::vector<std::string> paths, cells;
        // two of them have one path: then the listing gives some of them wrong ones
        bool is_confused = false;
    };
    class Index;
    struct Node {
        Number circuit;
        std::string name;
        double value;
    };
    struct Block { // some elements of one kind beside each other: a row for each value
        std::string kind;
        std::vector<std::string> labels, regions;
        std::vector<double> values;
        std::uint32_t first = 0, count = 0; // in `elements_`
    };
    struct Element {
        Number circuit;
        std::uint32_t block;
        std::string name;
    };
    bool parse(const Point& point);

    // ---- its places in the netlist
    struct Instance {
        // null: the netlist has only the line of this instance, or nothing
        const Cell* cell = nullptr;
        const Call* call = nullptr; // that makes it, of the cell of `parent`
        Number parent = kNone;
        // where its own nets and its parts start in `volts_` and `parts_`
        std::size_t net = 0, part = 0;
    };
    // `of`: how much of the printed current is its own
    struct Share {
        std::uint32_t element = kNone;
        double of = 1;
    };
    // by the name as the listing has it
    using Groups = std::unordered_map<std::string, std::vector<std::uint32_t>>;
    struct Names {
        Groups nets, parts;
        std::vector<const ElementLine*> lines; // of the parts
        std::size_t devices = 0;               // the parts from there on are calls
    };
    const Names& names_of(const Cell& cell);

    void place_circuits();
    void place_elements(Number circuit);
    void place_devices_of_pdk(Number circuit);
    // in an instance and in what is below it
    std::uint32_t only_element(Number circuit, std::string_view kind) const;
    void find_twins(Number circuit);
    void sum_currents();
    // into the pins of a device. False: not known
    bool currents_of(std::uint32_t element, std::vector<double>& into) const;
    bool is_blank(std::uint32_t element) const;
    void place_nets();
    void tell_apart(); // the nets that have one name in the listing
    bool fits() const; // it is a simulation of this netlist
    template <class F>
    void for_each_voltage(F f) const;

    static constexpr std::size_t kNoNet = ~std::size_t{0};
    std::size_t net_of(Number circuit, NodeId node) const;
    using Pin = std::pair<std::size_t, NodeId>; // the net, or the node of a pin without one
    std::vector<Pin> pins_of(Number circuit, const std::vector<NodeId>& nodes) const;
    bool can_be_one(const std::vector<Pin>& one, const std::vector<Pin>& other) const;
    double volts_at(std::size_t net) const { return net == kNoNet ? NAN : volts_[net]; }
    std::uint32_t element_of(Number circuit, std::size_t part) const {
        return circuit == kNone || circuits_[circuit].cell == nullptr
                   ? kNone
                   : parts_[circuits_[circuit].part + part].element;
    }
    double value_of(std::uint32_t element, std::string_view label) const;
    Number child(Number circuit, std::string_view name) const;

    Navigator& in_;
    const Circuit& circuit_;

    std::string file_;
    FileStamp stamp_; // of when its points were found: `Point` says where each one is in it
    std::vector<Point> points_;
    std::vector<Directory> directories_;
    std::size_t open_ = 0;

    // Of the open point
    std::vector<Node> nodes_;       // by their circuits
    std::vector<Element> elements_; // as they are printed
    std::vector<Block> blocks_;
    std::size_t node_letters_ = 8, element_letters_ = 8; // so many a name has at most
    std::vector<std::string> paths_;                     // of the circuits, in small letters
    std::unordered_map<std::string, Number> numbers_;    // of the paths
    std::vector<Instance> circuits_;
    std::vector<std::vector<Number>> inside_; // the instances in each one
    // of each circuit in `by_circuit_` and in `nodes_`
    std::vector<std::size_t> first_element_, first_node_;
    std::vector<std::uint32_t> by_circuit_;
    // of a netlist of definitions: the path of each top cell in the listing
    std::vector<std::pair<std::string, CellId>> tops_;
    std::unordered_map<const Cell*, Names> names_;
    std::vector<double> volts_;
    std::vector<Share> parts_;
    std::size_t shared_ = 0; // where the nets of all levels start in `volts_`
    // nets with one name in the listing, and its values
    struct Doubt {
        std::vector<std::size_t> nets;
        std::vector<double> values;
    };
    std::vector<Doubt> doubts_;
    // nets of the test bench around a netlist of definitions
    std::unordered_set<std::size_t> ports_;
    // An instance that is the same as others on the same nets → the one that has the values of all,
    // and the sum of their `m`
    std::unordered_map<Number, std::pair<Number, double>> twins_;

    // into an instance. NaN: not known
    struct Flow {
        std::vector<double> ports;
        std::vector<std::pair<NodeId, double>> shared;
    };
    std::vector<Flow> flows_;

    // How well it fits
    std::size_t known_ = 0, placed_ = 0, unplaced_ = 0, silent_ = 0, checked_ = 0, odd_ = 0,
                unsure_count_ = 0;
    // those of the listing that have the name of a net here, and the others
    std::size_t found_nodes_ = 0, lost_nodes_ = 0;
    std::vector<std::string> unsure_;
    double power_ = NAN; // of the voltage sources
};

} // namespace spice::view
