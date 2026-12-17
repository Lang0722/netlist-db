// What the net answers (net_info.h, trace_net.h) share: the instance that a
// scope path names, the nets of an instance with the blocks of its included
// DSPF, the net that a name names there, and how its pins and joins are
// shown. Nets are the engine's (elab/instance_nets.h).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "dspf/files.h"
#include "dspf/logical.h"
#include "elab/instance_nets.h"
#include "hier/path.h"
#include "models/selector.h"
#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

// An instance that a net answer reads: the root, an instance on the path
// asked, or one below it that a trace reaches
struct NetInstance {
    InstancePath path;                 // from the top level to it, its models entered
    const SubcktDef* def = nullptr;    // null: the top level
    const ElementLine* line = nullptr; // the X line that makes it; null for the root
    std::string name;                  // its path, in lower case; empty: the root
    bool start = false;                // the root, where the walk starts
    // Of an instance below the path asked: its parameters and active branches
    std::unique_ptr<LevelScope> scope;
};

// One question about nets: the session and what its lookups share
class NetQuestion {
  public:
    explicit NetQuestion(const Session& session);

    const Session& session() const { return session_; }
    const std::unordered_set<std::string>& globals() const { return globals_; }
    Selector& selector() { return selector_; }

    // `path` from the root of the session
    bool find_path(std::string_view path, FoundPath& found, PathError& error);
    // The included DSPFs of `def` (null: the top level), in load order
    const std::vector<const dspf::IncludedDspf*>& included(const SubcktDef* def);
    // The parasitic lines of the file of `dspf`, read on first use; null
    // with `error` when the file is not the one that the load read, or cannot
    // be read. The file is checked once a question.
    const dspf::ParasiticLines* parasitic_lines(const dspf::IncludedDspf& dspf, QueryError& error);
    const std::vector<dspf::BackAnnotated>& back_annotated();
    bool any_dspf();

    // The instance that `line` (an X line of `above`) makes, bound to `def`
    NetInstance child(const NetInstance& above, const ElementLine& line, const SubcktDef& def);

  private:
    const Session& session_;
    std::unordered_set<std::string> globals_;
    Selector selector_;
    std::vector<std::pair<const SubcktDef*, std::vector<const dspf::IncludedDspf*>>> included_;
    std::vector<std::pair<const dspf::IncludedFile*, const dspf::ParasiticLines*>> lines_;
    bool has_any_ = false;
    bool any_known_ = false;
};

// The instances from the root to the scope asked
struct NetChain {
    FoundPath found;
    std::vector<NetInstance> levels; // the root first
    std::vector<std::string> caveats;
    // For a scope inside the levels that an included DSPF flattens: the start
    // of its names in the instance at the end (lower case, with the divider)
    std::string flat_prefix;

    const NetInstance& end() const { return levels.back(); }
};

// A device, or an X line that makes no instance, has no nets. A level that
// an included DSPF flattens has the nets of the instance that holds its names.
bool net_chain(NetQuestion& question, std::string_view scope_path, NetChain& chain,
               QueryError& error);

// A pin of a parasitic R or C of an included DSPF
struct ParasiticPin {
    std::uint32_t line = 0; // of the file
    std::uint32_t pin = 0;  // from 0
    std::string element;    // as written
    bool resistor = true;
    std::string node; // as written
};

// The nets of one instance, with the included DSPFs of its definition
class InstanceView {
  public:
    // `instance` and `question` must outlive this
    InstanceView(NetQuestion& question, const NetInstance& instance);

    const NetInstance& instance() const { return instance_; }
    const InstanceNets& nets() const { return nets_; }
    // The first gives the nets (dspf/logical.h); null when none
    const dspf::IncludedDspf* dspf() const { return dspf_.empty() ? nullptr : dspf_.front(); }
    const std::vector<const dspf::IncludedDspf*>& all_dspf() const { return dspf_; }

    // The logical net of `node`, and the ports on it
    dspf::LogicalNet logical_net(std::string_view node) const;
    std::vector<std::size_t> ports_on(const dspf::LogicalNet& net) const;
    // The pins of the nodes of `net`, each through its `.connect` net
    std::vector<LinePin> pins_on(const dspf::LogicalNet& net) const;
    // A net named as this level writes it: ground as `node` when it is a
    // ground name, else `0`; by its block or `.connect` name; else as a port,
    // else as the first line that names it; empty when no port and no line
    // names `node`
    std::string spelling(const dspf::LogicalNet& net, std::string_view node) const;
    // The nodes of element `k` of `nets().elements()`, as written
    std::vector<std::string_view> nodes(std::size_t k) const;

  private:
    const NetInstance& instance_;
    std::vector<const dspf::IncludedDspf*> dspf_;
    InstanceNets nets_;
};

// The key of a net (elab/instance_nets.h) of a logical net
std::string net_key(const dspf::LogicalNet& net);

// A net found by its name in an instance
struct FoundNet {
    std::string asked_key;  // `node_key` of the name asked, before `.connect`
    dspf::LogicalNet net;   // in the logical view, the logical net
    std::string key;        // of `net`
    std::vector<LinePin> pins;
    std::vector<ParasiticPin> parasitic; // physical view, in line order
    std::string spelled; // for a node that only parasitic lines name; else empty
    bool is_ground = false;
    bool is_global = false;
    std::vector<std::size_t> ports; // on the net, in the view asked
    bool only_parasitic = false;    // only parasitic R and C touch it (logical view)

    // Pins (also parasitic only), a port, ground or global, a DSPF net, or
    // nodes that `.connect` joins
    bool is_a_net() const;
};

// `asked`: not empty, any letter case. False when there is no such net, with
// the close names when `suggest`. With an included DSPF, the parasitic lines
// are read; an error of that read is the error.
bool find_net(NetQuestion& question, const InstanceView& view, std::string_view asked,
              NetView in_view, bool suggest, FoundNet& found, QueryError& error);

// Its DSPF block, ground as asked, the node that `.connect` keeps for a
// joined node, else as the level writes it
std::string shown_name(const InstanceView& view, const FoundNet& found, std::string_view asked);

// The elements among `pins` whose nodes are not known to the engine (no
// reader of their kind): their node lists are not trusted. As written.
std::vector<std::string> unread_on(const InstanceView& view, const std::vector<LinePin>& pins);

// The names of the element lines of the instance's definition that a load
// error skipped (their pins are not known), in lower case
std::vector<std::string> skipped_in(const Session& session, const SubcktDef* def);

// The caveat of the lines that a load error skipped in a definition
std::string skipped_caveat(std::size_t count);

// The `.connect` net that holds `net` (by key), as its statements write it
struct ConnectedNet {
    std::vector<std::string_view> nodes;          // each once, as first written
    std::vector<const Item<Connect>*> statements; // those that join its nodes
    bool ground_replaced = false; // ground joins it, and it keeps another name
};
bool connected_net(const InstanceView& view, const std::string& net, ConnectedNet& joined);

// The caveats of the `.connect` statements on a net
constexpr const char* kConnectRule =
    "HSPICE keeps the first node of the first `.connect` statement of the net, measured: decks "
    "of `scripts/hspice_kit/connect`";
constexpr std::size_t kMaxListed = 20;
std::string statement_places(const Session& session,
                             const std::vector<const Item<Connect>*>& statements);
// `.connect` lines of the `.alter` runs on the net `net` of the top level, or
// on the node `asked`
std::vector<std::string> connect_alter_caveats(const Session& session, const InstanceView& view,
                                               const std::string& net,
                                               const std::string& asked);
// "`.connect` joins nodes of the DSPF nets ...", when it joins blocks
std::string joined_blocks_caveat(const dspf::LogicalNet& net);

// "path:line" of a line of the parse
std::string loc_text(const Session& session, const SourceFile* file, std::uint32_t line);
// The items, at most `max`, then "and N more"
std::string capped_list(const std::vector<std::string>& items, std::size_t max);

// The first caveat of a kind, with the count of the others
class Capped {
  public:
    explicit Capped(const char* what) : what_(what) {}
    void add(std::string text);
    void add_to(std::vector<std::string>& caveats) const;

  private:
    const char* what_;
    std::string first_;
    std::size_t more_ = 0;
};

// The role of pin `pin` of `line` in `instance`: `d`, `g`, ..., the port
// name of the definition an X line binds to, or `n1`, `n2`, ...; `bound`:
// the definition, null when the X line binds to none or to one of another
// port count
std::string pin_role(const ElementLine& line, std::size_t pin, std::size_t nodes,
                     const SubcktDef* bound);
// The definition that an X line at the end of `path` binds to (null: none)
const SubcktDef* binding(const InstancePath& path, const ElementLine& line);

} // namespace spice::query
