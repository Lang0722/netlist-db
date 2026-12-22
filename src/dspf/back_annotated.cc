// The read of the DSPF files of `.option sim_dspf`, and how their names fit
// the netlist below the scope.
#include "dspf/back_annotated.h"

#include <cstdio>
#include <unordered_set>
#include <utility>

#include "deck/paths.h"
#include "dspf/format/scanner.h"
#include "dspf/terminal.h"
#include "hier/instance.h"
#include "hier/path.h"
#include "hier/roots.h"
#include "models/instance_nodes.h"
#include "text/chars.h"

namespace spice::dspf {

namespace {

using std::string;
using std::string_view;

void options_of(const Level& level, std::vector<const Item<Option>*>& out) {
    for (const Item<Option>& option : level.options) out.push_back(&option);
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) options_of(branch.level, out);
    }
    for (const SubcktDef& def : level.subckts) options_of(def.body, out);
}

std::vector<const Item<Option>*> options_named(const Netlist& netlist, string_view name) {
    std::vector<const Item<Option>*> all;
    options_of(netlist.top, all);
    std::vector<const Item<Option>*> named;
    for (const Item<Option>* option : all) {
        if (equals_ignore_case(option->text((*option)->name), name)) named.push_back(option);
    }
    return named;
}

// The text of its value without the quotes around it; empty when not set
string_view unquoted_value(const Item<Option>& option) {
    const Value& value = option->value;
    if (!value.is_set()) return {};
    string_view text = trim_end(trim_start(option.text(value.text())));
    const auto is_quote = [](char c) { return c == '\'' || c == '"'; };
    while (!text.empty() && is_quote(text.front())) text.remove_prefix(1);
    while (!text.empty() && is_quote(text.back())) text.remove_suffix(1);
    return text;
}

bool can_open(const string& path) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) return false;
    std::fclose(file);
    return true;
}

// The names of a path joined by `divider`, with where each starts
std::vector<std::pair<std::size_t, string_view>> split_names(string_view path,
                                                             string_view divider) {
    std::vector<std::pair<std::size_t, string_view>> names;
    std::size_t start = 0;
    for (std::size_t cut = path.find(divider); cut != string_view::npos;
         cut = path.find(divider, start)) {
        names.emplace_back(start, path.substr(start, cut - start));
        start = cut + divider.size();
    }
    names.emplace_back(start, path.substr(start));
    return names;
}

// The instances below a scope that the names of a file reach, each found
// once (a file has millions of names that share their instances)
class NamesBelow {
  public:
    NamesBelow(const Netlist& netlist, const TopLevel& top, const SubcktDef* root,
               const Target& target, string divider)
        : finder_(netlist, top), selector_(netlist.top, top.active.branches),
          divider_(std::move(divider)) {
        if (target.kind == Target::Kind::Def) {
            root_ = target.def;
        } else {
            root_ = root;
            base_ = target.path;
        }
        Instance scope;
        scope.below.def = target.def;
        PathError ignored;
        finder_.find(root_, base_, PathWant::Instance, scope.found, ignored);
        levels_.push_back(std::move(scope));
    }

    const InstanceBelow& level(std::uint32_t id) const { return levels_[id].below; }
    std::size_t size() const { return levels_.size(); }

    // `path`: names joined by the divider, any letter case; empty: the scope
    bool instance(string_view path, std::uint32_t& id, NameMiss& miss) {
        id = 0;
        if (path.empty()) return true;
        const string key = ascii_lower(path);
        const auto known = known_.find(key);
        if (known != known_.end()) {
            id = known->second.id;
            miss = known->second.miss;
            return known->second.found;
        }
        Known made;
        made.found = find(path, made.id, made.miss);
        known_.emplace(key, made);
        id = made.id;
        miss = made.miss;
        return made.found;
    }

    // The element `path` names: its last name in the instance the others name
    bool element(string_view path, std::uint32_t& id, const ElementLine*& line, NameMiss& miss) {
        const std::size_t cut = path.rfind(divider_);
        const string_view above = cut == string_view::npos ? string_view() : path.substr(0, cut);
        const std::size_t start = cut == string_view::npos ? 0 : cut + divider_.size();
        if (!instance(above, id, miss)) return false;
        const auto& names = elements(id);
        const auto found = names.find(ascii_lower(path.substr(start)));
        if (found != names.end()) {
            line = found->second;
            return true;
        }
        miss = NameMiss{NameMiss::Why::NoElement, start,  path.size(), levels_[id].below.path,
                        levels_[id].below.def,    nullptr};
        return false;
    }

    // Whether `node` is a port of the instance `id` or a node of one of its
    // element lines, also through `.connect`
    bool has_net(std::uint32_t id, string_view node) {
        Instance& it = levels_[id];
        if (!it.has_nets) read_nets(it);
        return it.nets.count(it.joins.net_of(node)) != 0;
    }

    const InstancePath& path_of(std::uint32_t id) const { return levels_[id].found.levels; }

  private:
    struct Instance {
        InstanceBelow below;
        FoundPath found;
        bool has_nets = false;
        ConnectJoins joins;
        std::unordered_set<string> nets; // the net of each node and port
        bool indexed = false;
        std::unordered_map<string, const ElementLine*> elements; // by name in lower case
    };
    struct Known {
        bool found = false;
        std::uint32_t id = 0;
        NameMiss miss;
    };

    const std::unordered_map<string, const ElementLine*>& elements(std::uint32_t id) {
        Instance& it = levels_[id];
        if (!it.indexed) {
            for (const ElementLine* line : elements_of(it.found.levels.back())) {
                it.elements.emplace(ascii_lower(line->name()), line);
            }
            it.indexed = true;
        }
        return it.elements;
    }

    void read_nets(Instance& it) {
        InstancePath& path = it.found.levels;
        for (PathLevel& level : path) selector_.enter(level);
        it.joins = instance_joins(connects_of(path.back()), path, it.below.def, selector_);
        std::vector<string_view> nodes = port_names(it.below.def);
        for (const ElementLine* line : elements_of(path.back())) {
            instance_nodes(*line, path, selector_, nodes);
        }
        for (string_view node : nodes) it.nets.insert(it.joins.net_of(node));
        it.has_nets = true;
    }

    bool find(string_view path, std::uint32_t& id, NameMiss& miss) {
        const auto names = split_names(path, divider_);
        string below;
        for (const auto& name : names) {
            if (!below.empty()) below += '.';
            below += ascii_lower(name.second);
        }
        const string full = base_.empty() ? below : base_ + "." + below;
        const std::size_t offset = full.size() - below.size();
        FoundPath found;
        PathError error;
        // The name at `at` in `full`, and the instance before it
        auto missed = [&](std::size_t at, NameMiss::Why why, const SubcktDef* def,
                          const ElementLine* line) {
            std::size_t k = 0;
            for (std::size_t dot = below.find('.'); dot != string::npos && dot + offset < at;
                 dot = below.find('.', dot + 1)) {
                ++k;
            }
            miss.why = why;
            miss.start = names[k].first;
            miss.end = names[k].first + names[k].second.size();
            miss.at = k == 0 ? string() : below.substr(0, at - offset - 1);
            miss.def = def;
            miss.line = line;
            return false;
        };
        if (!finder_.find(root_, full, PathWant::Instance, found, error)) {
            switch (error.kind) {
            case PathError::Kind::NotAnInstance:
                return missed(error.at, NameMiss::Why::NotInstance, error.def, error.line);
            case PathError::Kind::NotFollowed:
                return missed(error.at, NameMiss::Why::Unbound, error.def, error.line);
            default:
                return missed(std::max(error.at, offset), NameMiss::Why::NoElement, error.def,
                              nullptr);
            }
        }
        const std::size_t last = full.size() - names.back().second.size();
        const SubcktDef* holder = found.steps[found.element_level()].def;
        if (!found.makes_instance) {
            const bool is_x = found.element->kind() == RecordKind::SubcktCall;
            return missed(last, is_x ? NameMiss::Why::Unbound : NameMiss::Why::NotInstance, holder,
                          found.element);
        }
        Instance made;
        made.below.path = below;
        made.below.def = found.binds_to;
        made.found = std::move(found);
        levels_.push_back(std::move(made));
        id = static_cast<std::uint32_t>(levels_.size() - 1);
        return true;
    }

    PathFinder finder_;
    Selector selector_;
    string divider_;
    const SubcktDef* root_ = nullptr;
    string base_;                             // the instance path of the scope
    std::vector<Instance> levels_;            // the scope first
    std::unordered_map<string, Known> known_; // by path below, in lower case
};

// No scope: the root; else an instance path, else a definition
bool find_target(const Netlist& netlist, const TopLevel& top, const SubcktDef* root,
                 string_view scope, Target& target) {
    if (scope.empty()) {
        target = Target{Target::Kind::Instance, "", root};
        return true;
    }
    string path = ascii_lower(scope);
    for (char& c : path) {
        if (c == '/') c = '.';
    }
    std::vector<string> readings = {path};
    if (path.find('.') == string::npos) readings.push_back("x" + path);
    PathFinder finder(netlist, top);
    for (const string& reading : readings) {
        FoundPath found;
        PathError ignored;
        if (finder.find(root, reading, PathWant::Instance, found, ignored) &&
            found.makes_instance) {
            target = Target{Target::Kind::Instance, found.path, found.binds_to};
            return true;
        }
    }
    const FoundDefinition def = find_definition(netlist, scope);
    if (def.result != FoundDefinition::Result::Found) return false;
    target = Target{Target::Kind::Def, "", def.def};
    return true;
}

// Whether `pin` names a terminal of `line`, which is at the end of `path`: a
// port, by number or name, of the subckt an X line binds to
bool pin_fits(const ElementLine& line, const InstancePath& path, string_view pin,
              const SubcktDef*& binds_to) {
    if (line.kind() != RecordKind::SubcktCall) {
        std::vector<string_view> nodes;
        line_nodes(line, nodes);
        std::size_t terminal = 0;
        return terminal_of(line.kind(), ascii_lower(line.name().front()), nodes.size(), pin,
                           terminal);
    }
    binds_to = find_subckt(path, line.text(line.subckt_call().subckt));
    if (binds_to == nullptr) return false;
    const std::vector<Span>& ports = binds_to->def->ports;
    std::size_t number = 0;
    if (terminal_number(pin, number) && number >= 1 && number <= ports.size()) return true;
    for (Span port : ports) {
        if (equals_ignore_case(text_of(binds_to->file->text, port), pin)) return true;
    }
    return false;
}

// Keeps the blocks, and fits their `*|I` records as they come
class BackAnnotSink : public Sink {
  public:
    BackAnnotSink(BackAnnotated& out, NamesBelow& names) : out_(out), names_(names) {}

    void block(const ReadBlock& read) override {
        const BlockBuf& buf = read.buf;
        const auto index = static_cast<std::uint32_t>(out_.blocks.size());
        for (const InstPin& pin : buf.inst_pins) {
            record(index, buf.written(pin.instance), buf.written(pin.pin));
        }
        out_.blocks.push_back(held_net(read));
    }

  private:
    void record(std::uint32_t block, string_view instance, string_view pin) {
        ++out_.records;
        if (instance.find(out_.source.facts.chars.divider) != string_view::npos) {
            out_.hierarchical = true;
        }
        RecordMiss record;
        record.block = block;
        std::uint32_t id = 0;
        const ElementLine* line = nullptr;
        if (!names_.element(instance, id, line, record.miss)) {
            record.kind = record.miss.end == instance.size() ? RecordMiss::Kind::DeviceMissing
                                                             : RecordMiss::Kind::InstanceMissing;
            if (out_.not_expanded.empty() || out_.not_expanded.back() != block) {
                out_.not_expanded.push_back(block);
            }
        } else if (pin_fits(*line, names_.path_of(id), pin, record.binds_to)) {
            ++out_.resolved;
            return;
        } else {
            record.kind = RecordMiss::Kind::PinUnknown;
            record.line = line;
        }
        record.instance = string(instance);
        record.pin = string(pin);
        out_.record_misses.push_back(std::move(record));
    }

    BackAnnotated& out_;
    NamesBelow& names_;
};

// How a block name fits the scope
BlockFit fit_block(BackAnnotated& out, NamesBelow& names, string_view name) {
    BlockFit fit;
    if (names.has_net(0, name)) return fit;
    const string& divider = out.source.facts.chars.divider;
    const std::size_t cut = name.rfind(divider);
    if (cut == string_view::npos || cut == 0 || cut + divider.size() == name.size()) {
        fit.kind = BlockFit::Kind::Unmatched;
        return fit;
    }
    out.hierarchical = true;
    NameMiss miss;
    if (!names.instance(name.substr(0, cut), fit.instance, miss)) {
        fit.kind = BlockFit::Kind::InstanceMissing;
        fit.miss = static_cast<std::uint32_t>(out.misses.size());
        out.misses.push_back(std::move(miss));
        return fit;
    }
    fit.net_at = static_cast<std::uint32_t>(cut + divider.size());
    const bool has = names.has_net(fit.instance, name.substr(fit.net_at));
    fit.kind = has ? BlockFit::Kind::Below : BlockFit::Kind::NetMissing;
    return fit;
}

string net_entry(string_view instance, string_view net) {
    return string(instance) + " " + node_key(net);
}

// Reads the names of the blocks and fits them, then the blocks
void back_annotate(const Netlist& netlist, const TopLevel& top, const SubcktDef* root,
                   BackAnnotated& out) {
    Heads heads;
    if (!read_facts(out.path, WantWords::No, heads, out.error.message)) {
        out.status = BackAnnotated::Status::ReadFailed;
        return;
    }
    Source& source = out.source;
    source.path = out.path;
    if (!Stamp::of(out.path, source.stamp, out.error.message)) {
        out.status = BackAnnotated::Status::ReadFailed;
        return;
    }
    source.facts = std::move(heads.facts);
    NamesBelow names(netlist, top, root, out.target, source.facts.chars.divider);
    out.fits.reserve(heads.names.size());
    for (const string& name : heads.names) out.fits.push_back(fit_block(out, names, name));
    out.blocks.reserve(heads.names.size());

    Lines lines;
    BackAnnotSink sink(out, names);
    if (!lines.open(out.path, LineStart{}, Ahead::Thread, out.error.message) ||
        !Scanner(source.facts, sink).run(lines)) {
        if (out.error.message.empty()) out.error.message = lines.error();
        out.status = BackAnnotated::Status::ReadFailed;
        return;
    }
    // the names of the first pass are those of the blocks of the second
    if (!source.stamp.check(out.path, out.error) || out.blocks.size() != out.fits.size()) {
        out.error.changed = true;
        out.status = BackAnnotated::Status::ReadFailed;
        return;
    }
    for (std::uint32_t id = 1; id < names.size(); ++id) out.below.push_back(names.level(id));
    // ids from 1 are the instances below: `below` is from 0
    for (BlockFit& fit : out.fits) {
        if (fit.kind == BlockFit::Kind::Below || fit.kind == BlockFit::Kind::NetMissing) {
            --fit.instance;
        }
    }
    for (std::uint32_t k = 0; k < out.blocks.size(); ++k) {
        const BlockFit& fit = out.fits[k];
        const string& name = out.blocks[k].name;
        if (fit.kind == BlockFit::Kind::Below) {
            out.by_net.emplace(net_entry(out.below[fit.instance].path, name.substr(fit.net_at)), k);
        }
        out.by_net.emplace(net_entry("", name), k);
    }
}

} // namespace

bool BackAnnotated::block_of(string_view instance, string_view net, std::uint32_t& block) const {
    const auto found = by_net.find(net_entry(ascii_lower(instance), net));
    if (found == by_net.end()) return false;
    block = found->second;
    return true;
}

std::vector<SimDspfOption> sim_dspf_options(const Netlist& netlist) {
    std::vector<SimDspfOption> options;
    for (const Item<Option>* option : options_named(netlist, "sim_dspf")) {
        string_view rest = unquoted_value(*option);
        string_view first;
        string_view second;
        if (!next_word(rest, first)) continue;
        SimDspfOption read;
        read.in = option->file;
        read.pos = Pos{(*option)->name.start, (*option)->name.line};
        if (next_word(rest, second)) {
            read.scope = string(first);
            read.file = string(second);
        } else {
            read.file = string(first);
        }
        options.push_back(std::move(read));
    }
    return options;
}

bool sim_dspf_rail(const Netlist& netlist) {
    const std::vector<const Item<Option>*> items = options_named(netlist, "sim_dspf_rail");
    if (items.empty()) return false;
    const Value& value = (*items.back())->value;
    if (value.is_number()) return value.as_number() != 0;
    const string_view text = unquoted_value(*items.back());
    for (const string_view on : {"on", "1", "yes", "true"}) {
        if (equals_ignore_case(text, on)) return true;
    }
    return false;
}

std::vector<BackAnnotated> read_back_annotated(const Netlist& netlist, const TopLevel& top,
                                               const SubcktDef* root) {
    std::vector<BackAnnotated> files;
    const bool rail = sim_dspf_rail(netlist);
    for (SimDspfOption& option : sim_dspf_options(netlist)) {
        BackAnnotated dspf;
        dspf.path = join_path(folder_of(option.in->path), option.file);
        dspf.option = std::move(option);
        dspf.rail = rail;
        Stamp stamp;
        string ignored;
        if (!Stamp::of(dspf.path, stamp, ignored) || !can_open(dspf.path)) {
            dspf.status = BackAnnotated::Status::FileMissing;
        } else if (!find_target(netlist, top, root, dspf.option.scope, dspf.target)) {
            dspf.status = BackAnnotated::Status::ScopeUnknown;
        } else {
            back_annotate(netlist, top, root, dspf);
        }
        files.push_back(std::move(dspf));
    }
    return files;
}

} // namespace spice::dspf
