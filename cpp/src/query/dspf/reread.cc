#include "query/dspf/reread.h"

#include <algorithm>
#include <functional>

#include "query/dspf/format/scanner.h"
#include "query/names.h"
#include "query/netkey.h"
#include "query/show.h"
#include "text/chars.h"

namespace spice::query::dspf {

namespace {

using std::string;
using std::string_view;

// What a read does with each block of a definition: it gets the index of
// the block in its DSPF, and the block, and gives true to stop the read.
using EachBlock = std::function<bool(std::uint32_t, const ReadBlock&)>;

// The sink of a read of the blocks of one DSPF for one definition
class BlockSink : public Sink {
  public:
    BlockSink(const IncludedDspf& dspf, const EachBlock& each) : dspf_(dspf), each_(each) {}

    // (the statements of the parasitic lines are read from the held text)
    bool reads_text() const override { return true; }

    void block(const ReadBlock& block) override {
        if (stop_) return;
        // the file can have blocks of other definitions between them
        const std::vector<DspfNet>& nets = dspf_.blocks.nets;
        auto before = [](const DspfNet& net, std::uint32_t index) { return net.index < index; };
        const auto at = std::lower_bound(nets.begin(), nets.end(), block.buf.index, before);
        if (at == nets.end() || at->index != block.buf.index) return;
        stop_ = each_(static_cast<std::uint32_t>(at - nets.begin()), block);
    }

    bool done() const override { return stop_; }

  private:
    const IncludedDspf& dspf_;
    const EachBlock& each_;
    bool stop_ = false;
};

// Sets `error` to the error of the DSPF `dspf`, which cannot be read
// again for the reason `why`. Returns false.
bool reread_failed(const IncludedDspf& dspf, const ReadError& why, QueryError& error) {
    const string file = ticked(dspf.blocks.file);
    if (why.changed) {
        return query_failed(error, QueryError::Kind::SourceChanged,
                            "the DSPF " + file +
                                " changed since the load (its size or its modification time): "
                                "the lines of its blocks cannot be read again. Load the deck "
                                "again");
    }
    return query_failed(error, QueryError::Kind::SourceUnreadable,
                        "the DSPF " + file + " cannot be read again (" + why.message +
                            "): the lines of its blocks are not given");
}

// Reads the blocks `first` to `last` of `dspf` (indexes in its blocks)
// from the file, and gives each one to `each`.
bool read_blocks(const IncludedDspf& dspf, std::uint32_t first, std::uint32_t last,
                 const EachBlock& each, QueryError& error) {
    const std::vector<DspfNet>& nets = dspf.blocks.nets;
    const Source& source = *dspf.blocks.source;
    // one block: read on this thread; more: the next chunk on a thread
    const Ahead ahead = first == last ? Ahead::No : Ahead::Thread;
    Lines lines;
    ReadError why;
    if (!source.lines_at(nets[first].at, ahead, lines, why)) return reread_failed(dspf, why, error);
    BlockSink sink(dspf, each);
    Scanner scanner(source.facts, sink);
    if (scanner.run(lines, nets[first].index, nets[last].index)) return true;
    why.message = lines.error();
    return reread_failed(dspf, why, error);
}

// Reads every block of `dspf` from the file (see `read_blocks`).
bool read_all(const IncludedDspf& dspf, const EachBlock& each, QueryError& error) {
    const std::size_t blocks = dspf.blocks.nets.size();
    if (blocks == 0) return true;
    return read_blocks(dspf, 0, static_cast<std::uint32_t>(blocks - 1), each, error);
}

// Sets `words` to the name and the nodes of the parasitic line `k` of
// `buf`, as its first line writes them. False when the lines of the block
// are not held.
bool written_words(const BlockBuf& buf, std::size_t k, RcWords& words) {
    string_view text;
    if (!buf.statement(k, text)) return false;
    return read_rc_words(text.substr(0, text.find('\n')), words);
}

// The spelling in answers of a name that a parasitic line writes as
// `written`: that of the deck when it has the name
string spelled(const Database& db, string_view written) {
    Sym known;
    return string(db.names.find(written, known) ? db.name(known) : written);
}

// Whether the block `read` holds the node `name`: its resistors join it
// to the block, or it is the block node of one of its capacitors.
bool block_holds(const ReadBlock& read, string_view name) {
    const BlockBuf& buf = read.buf;
    Sym node;
    if (read.nodes == nullptr || !buf.find_node(name, node)) return false;
    if (read.nodes->holds(node)) return true;
    for (std::size_t k = 0; k < buf.rc.size(); ++k) {
        const RcLine& line = buf.rc[k];
        const bool first = pin_holds(read.pins[k], 0) && line.nodes[0] == node;
        if (first || (pin_holds(read.pins[k], 1) && line.nodes[1] == node)) return true;
    }
    return false;
}

// Notes in `facts` whether a parasitic line of the block `read` has a pin
// on the node `asked`, and its first spelling there; and adds to `close`
// the nodes of its parasitic lines whose names are close to `asked` and
// that the deck does not have, in their first spelling.
void note_node(const Database& db, const ReadBlock& read, string_view asked, NodeFacts& facts,
               NameSet& close) {
    const BlockBuf& buf = read.buf;
    auto is_close = [&](string_view name) {
        Sym known;
        return is_close_name(asked, name) && !db.names.find(name, known);
    };
    for (std::size_t k = 0; k < buf.rc.size(); ++k) {
        if (read.pins[k] == Pin::None) continue;
        bool same[2];
        bool near[2];
        for (std::size_t n = 0; n < 2; ++n) {
            const string_view name = buf.node_name(buf.rc[k].nodes[n]);
            same[n] = equals_ignore_case(name, asked);
            near[n] = is_close(name);
        }
        RcWords words;
        const bool named = same[0] || same[1] || near[0] || near[1];
        if (!named || !written_words(buf, k, words)) continue;
        for (std::size_t n = 0; n < 2; ++n) {
            if (same[n]) {
                facts.touched = true;
                if (facts.spelled.empty()) facts.spelled = string(words.nodes[n]);
            }
            if (near[n]) close.add(words.nodes[n]);
        }
    }
}

std::vector<string> names_of(const NameSet& set) {
    std::vector<string> names;
    for (std::size_t i = 0; i < set.size(); ++i) names.emplace_back(set.name(i));
    return names;
}

} // namespace

bool block_nodes(const IncludedDspf& dspf, std::uint32_t block, NameSet& nodes,
                 QueryError& error) {
    const DspfNet& net = dspf.blocks.nets[block];
    const bool of_ground = is_ground_name(net.name);
    bool unchecked = false;
    auto add = [&](string_view name) {
        if (of_ground || !is_ground_name(name)) nodes.add(name);
    };
    auto read = [&](std::uint32_t, const ReadBlock& read) {
        const BlockBuf& buf = read.buf;
        unchecked = buf.unchecked;
        for (const NodeName& record : buf.records) add(buf.node_name(record.node));
        for (std::size_t k = 0; k < buf.rc.size(); ++k) {
            for (std::size_t n = 0; n < 2; ++n) {
                if (pin_holds(read.pins[k], n)) add(buf.node_name(buf.rc[k].nodes[n]));
            }
        }
        return true;
    };
    if (!read_blocks(dspf, block, block, read, error)) return false;
    if (!unchecked) return true;
    return query_failed(error, QueryError::Kind::OverLimit,
                        "the `*|NET " + net.name + "` block of " + ticked(dspf.blocks.file) +
                            " is larger than the " + std::to_string(kBlockLimit >> 20) +
                            " MiB that the loader holds for one block (diagnostic "
                            "`dspf_block_too_large`): its lines are not listed");
}

bool parasitic_pins(const Database& db, DefId def, const NameSet& nodes,
                    std::vector<ParasiticPin>& pins, QueryError& error) {
    auto read = [&](std::uint32_t, const ReadBlock& read) {
        const BlockBuf& buf = read.buf;
        for (std::size_t k = 0; k < buf.rc.size(); ++k) {
            const RcLine& line = buf.rc[k];
            if (read.pins[k] == Pin::None) continue;
            const bool on[2] = {nodes.has(buf.node_name(line.nodes[0])),
                                nodes.has(buf.node_name(line.nodes[1]))};
            RcWords words;
            if ((!on[0] && !on[1]) || !written_words(buf, k, words)) continue;
            const ElemKind kind =
                line.letter == RcLetter::R ? ElemKind::Resistor : ElemKind::Capacitor;
            for (std::uint32_t n = 0; n < 2; ++n) {
                if (!on[n]) continue;
                pins.push_back({line.line, n, spelled(db, words.name), kind,
                                spelled(db, words.nodes[n])});
            }
        }
        return false;
    };
    pins.clear();
    for (const IncludedDspf& dspf : db.included_dspf) {
        if (dspf.def == def && !read_all(dspf, read, error)) return false;
    }
    return true;
}

bool node_facts(const Database& db, DefId def, string_view asked, NodeFacts& facts,
                QueryError& error) {
    facts = NodeFacts{};
    NameSet close;
    // (the block of a node is that of the first DSPF: `included_dspf`)
    bool is_first = true;
    auto read = [&](std::uint32_t block, const ReadBlock& read) {
        if (is_first && !facts.has_block && block_holds(read, asked)) {
            facts.has_block = true;
            facts.block = block;
        }
        note_node(db, read, asked, facts, close);
        return facts.has_block && facts.touched;
    };
    for (const IncludedDspf& dspf : db.included_dspf) {
        if (dspf.def != def) continue;
        if (!read_all(dspf, read, error)) return false;
        is_first = false;
    }
    facts.close = names_of(close);
    return true;
}

bool parasitic_named(const Database& db, DefId def, string_view name, NamedLine& found,
                     QueryError& error) {
    found = NamedLine{};
    NameSet close;
    for (const IncludedDspf& dspf : db.included_dspf) {
        if (dspf.def != def) continue;
        auto read = [&](std::uint32_t, const ReadBlock& read) {
            const BlockBuf& buf = read.buf;
            for (std::size_t k = 0; k < buf.rc.size(); ++k) {
                if (read.pins[k] == Pin::None) continue;
                const RcLine& line = buf.rc[k];
                const string_view written = buf.written(line.name);
                string_view text;
                const bool is_it = found.dspf == nullptr && equals_ignore_case(written, name);
                if (is_it && buf.statement(k, text)) {
                    found.dspf = &dspf;
                    found.line = line.line;
                    found.letter = line.letter;
                    found.statement = string(text);
                }
                if (is_close_name(name, written)) close.add(written);
            }
            return found.dspf != nullptr;
        };
        if (!read_all(dspf, read, error)) return false;
        if (found.dspf != nullptr) return true;
    }
    found.close = names_of(close);
    return true;
}

bool file_lines(const Database& db, std::uint32_t file, std::uint32_t first, std::uint32_t last,
                std::vector<string>& lines, QueryError& error) {
    lines.clear();
    // the nearest block start before the lines, in any definition
    const IncludedDspf* dspf = nullptr;
    LineStart start;
    for (const IncludedDspf& of_def : db.included_dspf) {
        if (of_def.file != file) continue;
        if (dspf == nullptr) dspf = &of_def;
        for (const DspfNet& net : of_def.blocks.nets) {
            if (net.at.line <= first && net.at.line >= start.line) start = net.at;
        }
    }
    if (dspf == nullptr) return true;
    Lines read;
    ReadError why;
    if (!dspf->blocks.source->lines_at(start, Ahead::No, read, why)) {
        return reread_failed(*dspf, why, error);
    }
    Line line;
    while (read.next(line) && line.number <= last) {
        if (line.number >= first) lines.emplace_back(line.body);
    }
    if (read.error().empty()) return true;
    why.message = read.error();
    return reread_failed(*dspf, why, error);
}

} // namespace spice::query::dspf
