// What a name means in a netlist. A designer, a model and another tool name one thing in many ways:
// XLDO.XAMP.MN0, or MN0 while its level is open; /I0/M7 as Virtuoso shows it; v(xldo.gate);
// error_amp, a cell.
#pragma once

#include <deque>
#include <string>
#include <string_view>
#include <vector>

#include "text/close_names.h"
#include "view/navigator.h"

namespace spice::view {

// A level, or an element or a net in it
struct Named {
    enum class What { Level, Element, Net };
    What what = What::Level;
    std::string at;   // the path of the level
    std::string name; // of the element or of the net there
    std::string cell; // of a level that was called by the name of its cell
    // Of an element. Its kind is "" for a block, `instance` for one whose cell the netlist does not
    // have: then `model` is the name of that cell
    std::string_view kind;
    std::string model;
    bool has_level = false; // its cell is there, and so a level (of a device of a PDK too)
    bool is_global = false; // a net of all levels, with no path before its name; the ground too

    bool is_device() const { return what == What::Element && !is_block(kind); }
    // The level that the name leads to: of an instance the one in it
    std::string level() const;
};

// What the session that answers about the signals of the level `path` calls the net, from its root
// (Navigator::signals_at). False: the net is below another root
bool name_from_root(Navigator& in, std::string_view path, const Named& net, std::string& name);

class NameReader {
  public:
    // `wants_net`: of an element and a net with one name the net is meant
    explicit NameReader(Navigator& in, bool wants_net = false) : in_(in), wants_net_(wants_net) {}

    // `name`: an element or a net of one of the levels `here`, a path from the top or from there,
    // or that of a cell. The first level that has it counts. Without a name, or with that of the
    // file: the top level. False: nothing has it
    bool read(std::string_view name, const std::vector<std::string>& here, Named& found);
    // The same from one level. `fault`: that nothing has it, and the names that are like it
    bool find(std::string_view name, const std::string& here, Named& found, std::string& fault);
    // For a name that nothing has: names that are only a few letters away from it. In a path the
    // first part counts that is not there. `gap`: which one that is, if it is not the last one
    std::vector<std::string> close_to(std::string_view name, const std::string& here,
                                      std::string& gap);
    // The level with this path, as the netlist writes it: `xldo.xamp` is `XLDO.XAMP`. False: there
    // is none
    bool read_path(std::string_view path, std::string& whole);
    // The path of the first copy of a cell. False: there is no cell with this name
    bool read_cell(std::string_view cell, std::string& path) const;
    // Whether it is the name of an element in one of these levels, or of a cell
    bool is_element_or_cell(std::string_view name, const std::vector<std::string>& here);

  private:
    struct Level {
        Place place;
        bool is_list = false; // of the top cells, in a netlist without a top level
    };
    using Levels = std::vector<Level>;

    bool enter(std::string_view path, Level& level);
    Levels enter_all(const std::vector<std::string>& paths);
    bool is_file(std::string_view name) const;
    const Definition* cell_named(std::string_view name) const;

    void set_call(const Level& level, const Call& call, Named& found) const;
    void set_device(const Level& level, const Device& device, Named& found) const;
    void set_net(std::string path, const Cell& cell, NodeId node, Named& found) const;
    bool element_in(const Level& level, std::string_view name, Named& found);
    bool net_in(const Level& level, std::string_view name, Named& found);
    bool is_on_net(const Cell& cell, NodeId node) const;
    bool net_below(const Level& level, std::string_view name, Named& found);
    bool in_level(const Level& level, std::string_view name, Named& found);
    bool without_letter(const Level& level, std::string_view name, Named& found) const;
    bool in_schematic(const Level& level, std::string_view name, Named& found);
    bool follow(Level level, std::string_view path, Named& found);
    // What a name that nothing has could be. `cells`: names that no text of the netlist holds
    struct Choices {
        std::vector<NameChoice> names;
        std::deque<std::string> cells;
    };
    void add_cell(CellId cell, std::string_view words, Choices& choices) const;
    void add_level(const Level& level, bool are_nets, Choices& choices) const;

    bool as_written(std::string_view name, const Levels& here, Named& found);
    bool as_drawn(std::string_view name, const Levels& here, Named& found);

    Navigator& in_;
    const bool wants_net_;
};

} // namespace spice::view
