// The read of an included DSPF for the parser, and those of a deck.
#include "dspf/read.h"

#include <memory>
#include <utility>

#include "deck/file_read.h"
#include "dspf/format/scanner.h"
#include "text/chars.h"

namespace spice::dspf {

namespace {

using std::string;
using std::string_view;

// Adds the blocks of a file to its `IncludedRead`
class BlockReader {
  public:
    BlockReader(Heads& heads, IncludedRead& read)
        : words_(heads.words), divider_(heads.facts.chars.divider), read_(read) {}

    void add(const BlockBuf& buf) {
        IncludedBlock held;
        held.net = held_net(buf);
        held.def = buf.tally.def_line;
        is_node_.assign(buf.nodes(), false);
        for (const RcLine& line : buf.rc) {
            if (line.pin == Pin::None) device(buf, line);
        }
        for (const NodeName& record : buf.records) {
            // a `*|P` or `*|I` name is a node of the netlist
            if (record.kind != NodeRecord::S || named_outside(buf, record.node)) {
                is_node_[record.node.index] = true;
            }
        }
        for (const RcLine& line : buf.rc) {
            if (line.pin == Pin::None) continue;
            if (held.def == kNoDefLine) held.def = line.def_line;
            add_prefixes_of(line.def_line, buf.word(line, 0));
            for (std::size_t n = 0; n < 2; ++n) {
                add_prefixes_of(line.def_line, buf.node_name(line.nodes[n]));
                if (pin_holds(line.pin, n) && named_outside(buf, line.nodes[n])) {
                    is_node_[line.nodes[n].index] = true;
                }
            }
        }
        if (held.def == kNoDefLine) held.def = buf.def_line;
        for (std::uint32_t node = 0; node < is_node_.size(); ++node) {
            if (is_node_[node]) held.node_names.emplace_back(buf.node_name(Sym{node}));
        }
        read_.blocks.push_back(std::move(held));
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
    IncludedRead& read_;
    std::vector<bool> is_node_; // by node of the block being read: see `node_names`
    // The last name whose prefixes were added: its definition and the part
    // before its last divider
    DefLine last_def_ = kNoDefLine;
    string last_above_;
};

} // namespace

void add_prefixes(string_view name, string_view divider, NameSet& out) {
    auto add = [&](string_view from) {
        for (std::size_t at = from.find(divider); at != string_view::npos;
             at = from.find(divider, at + divider.size())) {
            out.add(from.substr(0, at + divider.size()));
        }
    };
    add(name);
    if (!name.empty()) add(name.substr(first_char(name).len));
}

bool read_included(const string& path, DecodedText& text, IncludedRead& read, string& error) {
    Source& source = read.source;
    source.path = path;
    source.stamp = FileStamp::of(path);
    Heads heads;
    if (!read_facts(path, WantWords::Yes, heads, error)) return false;
    Lines lines;
    if (!lines.open(path, LineStart{}, Ahead::Thread, error)) return false;
    ParserText parser_text{text, read.lines, heads.notes};
    Scanner scanner(lines, heads.facts, true, &parser_text);
    BlockReader blocks(heads, read);
    read.blocks.reserve(heads.names.size());
    while (const BlockBuf* block = scanner.next()) blocks.add(*block);
    if (!lines.error().empty()) {
        error = lines.error();
        return false;
    }
    // both passes must read the same file
    ReadError changed;
    if (!source.check(changed)) {
        error = changed.text() + ": load the deck again";
        return false;
    }
    source.facts = std::move(heads.facts);
    return true;
}

bool read_for_parser(const string& path, SuppliedText& supplied) {
    if (!is_dspf_file(path)) return false;
    auto read = std::make_shared<IncludedRead>();
    if (read_included(path, supplied.text, *read, supplied.error)) supplied.notes = std::move(read);
    return true;
}

std::vector<IncludedFile> included_files(const Deck& deck) {
    std::vector<IncludedFile> files;
    for (std::size_t k = 0; k < deck.files.size(); ++k) {
        // (only `read_for_parser` gives notes: FileRead::notes)
        const void* notes = deck.reads[k] != nullptr ? deck.reads[k]->notes.get() : nullptr;
        if (notes == nullptr) continue;
        files.push_back({deck.files[k].get(), static_cast<const IncludedRead*>(notes)});
    }
    return files;
}

} // namespace spice::dspf
