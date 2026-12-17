// Reads the lines of an included DSPF again from its file (reread.h)
#include "query/old/dspf/reread.h"

#include <algorithm>
#include <functional>

#include "dspf/format/scanner.h"
#include "query/old/names.h"
#include "query/old/show.h"
#include "text/chars.h"

namespace spice::query::old::dspf {

namespace {

using std::string;
using std::string_view;

// Gets the index of the block in its DSPF; true stops the read.
using EachBlock = std::function<bool(std::uint32_t, const ReadBlock&)>;

// Reads the blocks of one DSPF for one definition
class BlockSink : public Sink {
  public:
    BlockSink(const IncludedDspf& dspf, const EachBlock& each) : dspf_(dspf), each_(each) {}

    // the statements of the parasitic lines are read from the held text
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

// Returns false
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

// `first`, `last`: indexes in the blocks of `dspf`
bool read_blocks(const IncludedDspf& dspf, std::uint32_t first, std::uint32_t last,
                 const EachBlock& each, QueryError& error) {
    const std::vector<DspfNet>& nets = dspf.blocks.nets;
    const spice::dspf::Source& source = *dspf.blocks.source;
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

bool read_all(const IncludedDspf& dspf, const EachBlock& each, QueryError& error) {
    const std::size_t blocks = dspf.blocks.nets.size();
    if (blocks == 0) return true;
    return read_blocks(dspf, 0, static_cast<std::uint32_t>(blocks - 1), each, error);
}

std::vector<string> names_of(const NameSet& set) {
    std::vector<string> names;
    for (std::size_t i = 0; i < set.size(); ++i) names.emplace_back(set.name(i));
    return names;
}

} // namespace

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

} // namespace spice::query::old::dspf
