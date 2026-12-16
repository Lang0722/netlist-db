#include "query/dspf/included/read.h"

#include <utility>

#include "query/paths/flattened.h"

namespace spice::query::dspf {

namespace {

using std::string;
using std::string_view;

class IncludedSink : public Sink {
  public:
    IncludedSink(Heads& heads, DecodedText& text, IncludedRead& read)
        : words_(heads.words),
          divider_(heads.facts.chars.divider),
          notes_(heads.notes),
          text_(text),
          read_(read) {
        read_.blocks.reserve(heads.names.size());
    }

    bool reads_text() const override { return true; }

    void block(const ReadBlock& block) override {
        const BlockBuf& buf = block.buf;
        IncludedBlock held;
        held.net = held_net(block);
        held.def = buf.tally.def_line;
        is_node_.assign(buf.nodes(), false);
        for (std::size_t k = 0; k < buf.rc.size(); ++k) {
            if (block.pins[k] == Pin::None) device(buf, buf.rc[k]);
        }
        for (const NodeName& record : buf.records) {
            // a `*|P` or `*|I` name is a node of the netlist
            if (record.kind != NodeRecord::S || named_outside(buf, record.node)) {
                is_node_[record.node.index] = true;
            }
        }
        for (std::size_t k = 0; k < buf.rc.size(); ++k) {
            const RcLine& line = buf.rc[k];
            const Pin pin = block.pins[k];
            if (pin == Pin::None) continue;
            if (held.def == kNoDefLine) held.def = line.def_line;
            add_prefixes_of(line.def_line, buf.written(line.name));
            for (std::size_t n = 0; n < 2; ++n) {
                add_prefixes_of(line.def_line, buf.node_name(line.nodes[n]));
                if (pin_holds(pin, n) && named_outside(buf, line.nodes[n])) {
                    is_node_[line.nodes[n].index] = true;
                }
            }
        }
        for (std::uint32_t node = 0; node < is_node_.size(); ++node) {
            if (is_node_[node]) held.node_names.emplace_back(buf.node_name(Sym{node}));
        }
        read_.blocks.push_back(std::move(held));
    }

    void line(std::uint32_t line, string_view full, bool parser_reads) override {
        const bool noted = line == notes_.first_non_utf8 || line == notes_.first_lone_cr;
        if (parser_reads) {
            text_.text += full;
        } else if (noted) {
            text_.text += '\n';
        } else {
            return;
        }
        read_.lines.push(line);
        if (line == notes_.first_non_utf8) text_.first_non_utf8 = read_.lines.lines();
        if (line == notes_.first_lone_cr) text_.lone_cr.push_back(read_.lines.lines());
    }

  private:
    // An R or C line that is a device: its nodes are netlist nodes
    void device(const BlockBuf& buf, const RcLine& line) {
        words_.add_line(buf.node_name(line.nodes[0]));
        words_.add_line(buf.node_name(line.nodes[1]));
        if (read_.stray.count++ == 0) read_.stray.first_line = line.line;
    }

    bool named_outside(const BlockBuf& buf, Sym node) const {
        return words_.may_hold(buf.node_name(node));
    }

    void add_prefixes_of(DefLine def, string_view name) {
        const std::size_t cut = name.rfind(divider_);
        if (cut == string_view::npos) return;
        // the nodes of one net share their prefixes: once for each run
        const string_view above = name.substr(0, cut);
        if (def == last_def_ && above == last_above_) return;
        last_def_ = def;
        last_above_.assign(above);
        add_prefixes(name, divider_, read_.prefixes[def]);
    }

    Words& words_; // of the lines that the parser reads
    const string& divider_;
    const DecodeNotes notes_;
    DecodedText& text_;
    IncludedRead& read_;
    std::vector<bool> is_node_; // by node of the block being read: see `node_names`
    // The last name whose prefixes were added: its definition and the part
    // before its last divider
    DefLine last_def_ = kNoDefLine;
    string last_above_;
};

} // namespace

bool read_included(const string& path, DecodedText& text, IncludedRead& read, string& error,
                   std::size_t limit) {
    Source& source = read.source;
    source.path = path;
    if (!Stamp::of(path, source.stamp, error)) return false;
    Heads heads;
    if (!read_facts(path, WantWords::Yes, heads, error)) return false;
    Lines lines;
    if (!lines.open(path, LineStart{}, Ahead::Thread, error)) return false;
    IncludedSink sink(heads, text, read);
    if (!Scanner(heads.facts, sink, limit).run(lines)) {
        error = lines.error();
        return false;
    }
    // both passes must read the same file
    ReadError changed;
    if (!source.stamp.check(path, changed)) {
        error = changed.text() + ": load the deck again";
        return false;
    }
    source.facts = std::move(heads.facts);
    return true;
}

} // namespace spice::query::dspf
