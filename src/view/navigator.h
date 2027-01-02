// What a designer, or an agent, asks about a loaded netlist: a level of the hierarchy by its path,
// a net through all levels, what has a name, and what looks like a mistake. The names are those of
// the netlist, as they are written. (The queries of src/query answer as HSPICE reads the deck.)
//
// A CDL export or a cell library has no instance at its top level. Its top cells,
// those that no other cell calls, stand there in place of instances, and a path starts with one:
// `TOPCELL.X1.X2`.
//
// A cell that nothing uses has no instance either, but a designer wants to see it. A path to it
// starts with its name in parentheses, which no name of an instance can have: `(OLDCELL).X1`.
#pragma once

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "elab/circuit_names.h"
#include "query/json.h"
#include "query/session.h"
#include "spice/eval.h"
#include "view/devices.h"
#include "view/kinds.h"
#include "view/parameters.h"

namespace spice::view {

using query::JsonWriter;

// An instance, or a cell that a path starts with
struct Place {
    std::string path; // `X1.X2`; below a top cell `TOP.X1.X2`
    std::string top;  // the start of such a path: `TOP`, `(OLDCELL)`; empty below the top level
    CellId start = 0; // the cell where the way starts: the root, or that of `top`
    Way way;          // the calls that lead to it
    const Cell* cell = nullptr;
};

// A net, in the instance where it is no port: its way from the start of a Place. The ground and a
// global net are at the start.
struct Net {
    Way way;
    NodeId node = kNoId;
};

// How many pins of each kind (End) are on a net
using Ends = std::array<Count, kEnds>;
inline void plus(Ends& sum, const Ends& more) {
    for (std::size_t k = 0; k < kEnds; ++k) sum[k] = add_counts(sum[k], more[k]);
}

// A definition of the netlist. In the circuit it is one cell for each set of parameters.
struct Definition {
    CellId cell = 0;      // the one of the instance `path`
    std::string path;     // its first instance, level by level
    bool is_used = false; // false: the circuit has none of it, and the path starts with `(`
    Count copies = 0;
};

struct Match;
class Results;
class Checker;

class Navigator {
  public:
    explicit Navigator(const query::Session& session);
    ~Navigator();

    // The session that answers about the signals in the level `path` (src/query). `rest`: the path
    // that the level has in it. A netlist of cells alone has no circuit: there it is another
    // session, whose root is the cell that the path starts with. So it is where a comment names the
    // nets of all levels (`*.GLOBAL vdd!` of a CDL export). One of these is kept, until this is
    // asked with a path that has another root
    const query::Session& signals_at(std::string_view path, std::string& rest);
    // Whether that is the same one for two levels, and the path of the second one in it
    bool have_one_root(std::string_view path, std::string_view other, std::string& rest);

    // The answers. Each is a JSON text; an error is `{"error": "..."}`.

    // A level; an empty path: the top level. `count` is the number of its elements, and `blocks`
    // that of the blocks among them. A flat netlist can have millions in one level, and nobody can
    // use an answer of 500 MB: a level with more than `most` of them comes with its blocks alone,
    // the first `most` of these, and without `matches` and the voltages. Then there are fewer
    // `elements` than `count` says, and `element` tells of the others, one by one.
    //
    // A block has the parameters on its line as they are written (`given`), and a level those that
    // it is called with (`passed`) and its defaults. `calculated` has the numbers of those that are
    // formulas.
    std::string children(std::string_view path, std::size_t most = 100000);
    // with the voltages of its nets
    std::string element(std::string_view path, std::string_view name);
    // The names of the parameters that a level has: on its line, as defaults of its cell, and in
    // its
    // `.param` lines (of the top level: those in the file of the netlist first). None: there are
    // none, or no such level
    std::vector<std::string> parameter_names(std::string_view path);
    // Some elements and nets of a level. `names`: those of the elements, and behind an empty one
    // those of the nets; `missing` has the names that are not there. `elements`: as in `children`.
    // `nets`: the ones asked for, and all that are on these elements, each with how many of them it
    // joins (`mine`), how many other elements of the level (`others`), and the first `most` of
    // those (`names`). `way`: its direction, if a cell had these elements alone and the net were a
    // pin of it
    std::string around(std::string_view path, std::size_t most,
                       const std::vector<std::string>& names);
    std::string cells() const; // each one once; `file`: it is in an included one
    std::string ports() const; // of each cell, in their order, with the defaults of its parameters
    std::string files() const; // all that were read
    std::vector<std::string> file_paths() const; // the same as texts
    // What is on the net `name` of a level, in it, above it and below it: at most `most` pins of a
    // kind
    std::string net(std::string_view path, std::string_view name, std::size_t most);
    // An extraction cuts a net into pieces, and `net` tells of one of them. This tells what is on
    // all pieces, but for the wires: at most `most` pins (`isMore`: there are more, and the numbers
    // are too small). `cuts`: the levels where pieces are, with the name of the net and those of
    // its other pieces; `wires`: the resistors and the capacitors of wires that are in memory.
    // `{}`: the net has no wires
    std::string whole_net(std::string_view path, std::string_view name, std::size_t most);
    // A net whose name only its pieces tell (`N_out_M1_d`), or a DSPF: the path of its level, and
    // its name there
    bool find_cut_net(std::string_view path, std::string_view name, std::string& at,
                      std::string& own);
    // Blocks, devices, nets and cells by a part of the name or a path; `here`: the level that is
    // open
    std::string find(std::string_view text, std::size_t most, std::string_view here);
    // The instances of a cell, where they stand, and how many copies they are
    std::string uses(std::size_t definition, std::size_t most) const;
    // Where to see a cell of the text: its instance that is nearest to the level `here`. Without a
    // name: the level with the element that starts in this line, which is in no cell of this file.
    // `wanted`: its name, when the text has changes that are not saved. Then it is the one of this
    // name that is nearest to the line
    std::string cell(std::string_view name, std::string_view file, std::uint32_t line,
                     std::string_view here, std::string_view wanted);
    // The devices in a level and in all below it, those of each cell once: at most `most`, behind
    // the first `from`
    std::string devices(std::string_view path, std::size_t most, std::size_t from);
    std::string content(std::string_view path); // how many devices of each model are in it
    // The analyses, temperatures, measures, parameters and options, and in `libraries` the sections
    // of libraries that the netlist takes (`.lib 'models.lib' tt`): those are the corner. What such
    // a section takes itself is not told
    std::string simulation() const;
    // The operating points in a listing of HSPICE (results.h). The answers of `children`, `devices`
    // and `checks` then have the values of the one that is open. Without a name: none any more
    std::string results(const std::string& file);
    std::string point(std::size_t number); // opens another one of them
    std::string open_results() const;      // the same answer again; `{}`: none is open
    // What looks like a mistake. `path`: only what is in this level and in those below it, with
    // their instances there; empty: all. The answer has how many there are of each level (error,
    // warning, note) and of each kind, and of each level the first 1,000 rows. `are_all`: all rows,
    // but of one kind the first 10,000
    std::string checks(std::string_view path, bool are_all = false);

  private:
    friend class Changes;
    friend class Finder;
    friend class Results;
    friend class Checker;
    friend class DeviceSearch;
    friend class DeviceSites;
    friend class NetWalk;
    friend class PieceWalk;
    friend class CellFile;
    friend class CellNeeds;
    friend class NameReader;

    const Cell& cell_at(CellId start, const Way& way) const {
        return circuit_.cells[way.empty() ? start : way.back()->cell];
    }
    CellId id_of(const Cell& cell) const {
        return static_cast<CellId>(&cell - circuit_.cells.data());
    }
    std::string name_of(const Cell& cell) const; // of its definition; empty for the top level

    // ---- places and names
    void find_tops();
    void find_definitions();
    bool find_place(std::string_view path, Place& at);
    std::string nearest(std::size_t definition, std::string_view here);
    bool find_net(const Place& at, std::string_view name, Net& net);
    Net home_of(CellId start, Way way, NodeId node) const;
    // `X1.X2.n`, as the simulator names it (below a top cell without its name)
    std::string full_name(CellId start, const Net& net) const;
    std::string_view port_name(const Cell& cell, std::size_t k) const;
    std::string net_name(const Cell& cell, NodeId node) const;
    std::vector<NodeId> port_nodes(const Cell& cell) const;
    std::string top_cells() const;
    // `call`: the line of this first instance, in the cell `above` of the same list; null for a
    // start
    struct Below {
        CellId cell;
        std::string path;
        Count copies;
        const Call* call = nullptr;
        std::size_t above = 0;
    };
    // `are_all`: with the cells that stand for a device
    std::vector<Below> below(const std::vector<Below>& starts, bool are_all = false) const;
    // false: there is no such level
    bool starts_at(std::string_view path, std::vector<Below>& starts);

    // ---- devices
    // `callee`: the cell of an X line, if the netlist has it
    static std::string pin_name(const ElementLine& line, std::string_view kind, std::size_t pin,
                                std::size_t pins, const SubcktDef* callee);
    // Whether the pin has this name, or is usually called so
    static bool is_pin(const ElementLine& line, std::string_view kind, std::size_t pin,
                       std::size_t pins, const SubcktDef* callee, std::string_view name);

    // ---- transistors that have to match, see match.h
    std::vector<Match> matches_in(const Cell& cell) const;
    void write_matches(JsonWriter& out, const Cell& cell) const;

    // ---- directions of the ports, see `reach_in`
    using Lines = std::unordered_set<const ElementLine*>;
    // of each node; `only`: what these elements do
    std::vector<unsigned> reach_in(const Cell& cell, const Lines* only = nullptr) const;
    std::vector<unsigned> reach_of(const Cell& cell) const; // of each port
    void add_written(const Cell& cell, std::vector<unsigned>& ports) const;
    static const char* direction(unsigned reach);
    static char bulks_of(unsigned reach); // 'n' or 'p': a port with bulks of that type only; else 0

    // ---- what is on the nets
    // A pin of a device on a net
    struct PinRow {
        std::string path; // of the instance with the device
        const Cell* cell = nullptr;
        const ElementLine* line = nullptr;
        const SubcktDef* callee = nullptr; // of a device of a PDK that is an X line
        std::string_view kind;
        std::size_t pin = 0, pins = 0; // the place on the line, and how many there are
        NodeId node = kNoId;
    };
    using PinRows = std::array<std::vector<PinRow>, kEnds>;
    void write_ends(JsonWriter& out, const Ends& counts, const PinRows& rows) const;
    struct CellEnds {
        std::vector<Ends> ports;     // on each port, in an instance of the cell
        std::vector<bool> is_unread; // the ports that go on in an extracted cell; empty: none
        std::unordered_map<std::size_t, Ends> globals; // on the nets of all levels
    };
    void make_ends(); // at the first question about a net
    // its text is a DSPF: the parasitic resistors and capacitors are not in memory
    bool is_extracted(const Cell& cell) const;
    void read_global_comments();
    // Of an own node of a cell that the comment `*.GLOBAL` of a CDL file names; else kNoGlobal
    static constexpr std::size_t kNoGlobal = ~std::size_t{0};
    std::size_t global_of(const Cell& cell, NodeId node) const;
    NodeId node_of_global(CellId cell, std::size_t global); // kNoId: the cell does not have it
    std::size_t global_named(std::string_view name);
    // The first instance, from the start of a path on, in which the net of all levels is. False:
    // nothing below the start is on it
    bool find_global(CellId start, std::size_t global, Net& net);

    void write_params(JsonWriter& out, const ElementLine& line) const;
    static void write_calculated(JsonWriter& out, const std::vector<Parameters::Value>& all);
    void write_defaults(JsonWriter& out, const Cell& cell) const;
    const std::string& usual_path(const std::string& path) const;
    void write_place(JsonWriter& out, const SourceFile* file, std::uint32_t line) const;
    std::uint32_t last_line(const SubcktDef& def) const;
    // The elements of a cell that are wanted, the X lines first. `at`: the number of the instance
    // in `results_`; `are_all`: with all values that the simulator prints
    using IsWanted = std::function<bool(const ElementLine& line, std::string_view kind)>;
    void write_elements(JsonWriter& out, const Cell& cell, Parameters& parameters, std::uint32_t at,
                        bool are_all, const IsWanted& is_wanted) const;
    std::vector<NodeId> all_nodes(const Cell& cell) const;
    void write_volts(JsonWriter& out, const Cell& cell, std::uint32_t at,
                     const std::vector<NodeId>& nodes) const; // by the names of the nets
    void write_element(JsonWriter& out, const Cell& cell, const ElementLine& line,
                       std::string_view kind, const std::vector<NodeId>& nodes,
                       const SubcktDef* callee, const std::vector<unsigned>* ways) const;
    template <class D>
    void write_values(JsonWriter& out, const Cell& cell, const D& device) const;

    const query::Session& session_;
    std::unique_ptr<query::Session> rooted_; // the last one of `signals_at`; null: none
    const Circuit& circuit_;
    CircuitNames names_;
    Devices devices_;          // what each line stands for
    std::vector<Count> below_; // the MOSFETs in one instance of each cell
    // the X lines in each cell but those that stand for one device
    std::vector<std::size_t> blocks_;
    std::vector<Count> copies_;
    std::vector<CellId> tops_;                 // of a netlist of definitions alone
    std::vector<std::vector<unsigned>> reach_; // of each port of each cell
    // `(oldcell)`: those that nothing uses, and no other of them
    std::unordered_map<std::string, CellId> loose_;
    std::vector<Definition> definitions_;      // those in use first, level by level
    std::vector<std::size_t> definition_of_;   // of each cell
    std::vector<CellEnds> ends_;               // of each cell
    std::vector<std::string> comment_globals_; // the names after `*.GLOBAL`
    // (a disk of the network is slow)
    mutable std::unordered_map<std::string, std::string> usual_paths_;
    std::unique_ptr<Results> results_;       // null: no listing is open
    std::shared_ptr<const Checker> checker_; // null: nobody has asked for the checks yet
    // those of the whole netlist, with this listing and its point, by `are_all`; empty: nobody has
    // asked yet
    std::array<std::string, 2> checks_;
};

std::string error_text(std::string_view what);

} // namespace spice::view
