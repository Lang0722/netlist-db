// The included DSPF files given to their definitions, and their parasitic
// lines read again on first use.
#include "dspf/included.h"

#include <algorithm>
#include <map>
#include <utility>

#include "hier/roots.h"
#include "text/chars.h"

namespace spice::dspf {

namespace {

using std::string_view;

// Ground is one node, whatever name it has
string_view node_name(string_view name) { return is_ground_name(name) ? "0" : name; }

void owners(const Level& level, const SubcktDef* def,
            std::vector<std::pair<const Level*, const SubcktDef*>>& out) {
    out.emplace_back(&level, def);
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) owners(branch.level, def, out);
    }
}

// The definitions (null: the top level) that the blocks of one file go to
class Holders {
  public:
    Holders(const Netlist& netlist, const IncludedFile& file) {
        std::vector<std::pair<const Level*, const SubcktDef*>> levels;
        owners(netlist.top, nullptr, levels);
        for (const SubcktDef* def : all_definitions(netlist)) {
            owners(def->body, def, levels);
            if (def->file == file.file) {
                subckts_[file.file_line(def->def->text.line)].push_back(def);
            }
        }
        for (const auto& level : levels) {
            const std::vector<const SourceFile*>& read = level.first->files;
            const bool includes_file = std::find(read.begin(), read.end(), file.file) != read.end();
            if (includes_file && std::find(top_.begin(), top_.end(), level.second) == top_.end()) {
                top_.push_back(level.second);
            }
        }
        fallback_ =
            subckts_.empty() ? std::vector<const SubcktDef*>{nullptr} : subckts_.begin()->second;
    }

    // Of a block whose first parasitic line is in `at`
    const std::vector<const SubcktDef*>& of(DefLine at) const {
        if (at == kNoDefLine) return fallback_;
        if (at == kTopLevelLines) return top_.empty() ? fallback_ : top_;
        const auto found = subckts_.find(at);
        return found == subckts_.end() ? fallback_ : found->second;
    }

  private:
    // By the file line of their `.SUBCKT`: one per place that includes the file
    std::map<DefLine, std::vector<const SubcktDef*>> subckts_;
    std::vector<const SubcktDef*> top_; // the levels that include the file
    std::vector<const SubcktDef*> fallback_;
};

// Keeps the parasitic lines of each block
class LinesSink : public Sink {
  public:
    explicit LinesSink(ParasiticLines& out) : out_(out) {}

    bool reads_text() const override { return true; }

    void block(const ReadBlock& block) override {
        const BlockBuf& buf = block.buf;
        for (std::size_t k = 0; k < buf.rc.size(); ++k) {
            const RcLine& rc = buf.rc[k];
            if (block.pins[k] == Pin::None || rc.held_at == RcLine::kNotHeld) continue;
            ParasiticLine line;
            line.at = out_.text.size();
            for (std::size_t w = 0; w < 3; ++w) {
                if (w > 0) out_.text += ' ';
                out_.text += buf.word(rc, w);
            }
            line.length = static_cast<std::uint32_t>(out_.text.size() - line.at);
            line.line = rc.line;
            line.block = buf.index;
            line.column = rc.words[0].start;
            line.letter = rc.letter;
            line.pin = block.pins[k];
            out_.lines.push_back(line);
        }
    }

  private:
    ParasiticLines& out_;
};

// Keeps the statement of the R or C line `line`
class StatementSink : public Sink {
  public:
    StatementSink(std::uint32_t line, std::string& text) : line_(line), text_(text) {}

    bool reads_text() const override { return true; }

    void block(const ReadBlock& block) override {
        const BlockBuf& buf = block.buf;
        for (std::size_t k = 0; k < buf.rc.size(); ++k) {
            string_view statement;
            if (buf.rc[k].line != line_ || !buf.statement(k, statement)) continue;
            text_ = std::string(statement);
        }
    }

  private:
    std::uint32_t line_;
    std::string& text_;
};

} // namespace

IncludedDspf::IncludedDspf(const SubcktDef* def, const IncludedFile& file)
    : def_(def), file_(&file) {}

void IncludedDspf::add_block(std::uint32_t index) {
    const auto k = static_cast<std::uint32_t>(blocks_.size());
    const IncludedBlock& block = file_->read.blocks[index];
    blocks_.push_back(index);
    resistors_ += block.net.r.count;
    capacitors_ += block.net.c.count;
    const Sym name = names_.intern(block.net.name);
    if (name.index == named_.size()) named_.push_back(k);
    for (const string_view node : nodes_of(k)) {
        const Sym sym = nodes_.intern(node_name(node));
        if (sym.index == first_.size()) {
            first_.push_back(k);
        } else if (first_[sym.index] != k) {
            std::vector<std::uint32_t>& later = later_[sym.index];
            if (later.empty() || later.back() != k) later.push_back(k);
        }
    }
}

bool IncludedDspf::block_named(string_view name, std::uint32_t& block) const {
    Sym sym;
    if (!names_.find(name, sym)) return false;
    block = named_[sym.index];
    return true;
}

bool IncludedDspf::first_block_of(string_view node, std::uint32_t& block) const {
    Sym sym;
    if (!nodes_.find(node_name(node), sym)) return false;
    block = first_[sym.index];
    return true;
}

std::vector<std::uint32_t> IncludedDspf::later_blocks_of(string_view node) const {
    Sym sym;
    if (!nodes_.find(node_name(node), sym)) return {};
    const auto later = later_.find(sym.index);
    return later == later_.end() ? std::vector<std::uint32_t>{} : later->second;
}

std::vector<string_view> IncludedDspf::nodes_of(std::size_t k) const {
    const IncludedBlock& block = this->block(k);
    const bool of_ground = is_ground_name(block.net.name);
    std::vector<string_view> nodes = {block.net.name};
    for (const std::string& node : block.node_names) {
        if (!of_ground && is_ground_name(node)) continue;
        const auto same = [&](string_view other) { return equals_ignore_case(other, node); };
        if (std::none_of(nodes.begin(), nodes.end(), same)) nodes.push_back(node);
    }
    return nodes;
}

std::vector<IncludedDspf> attach_included(const Netlist& netlist,
                                          const std::vector<IncludedFile>& files) {
    std::vector<IncludedDspf> out;
    for (const IncludedFile& file : files) {
        if (!file.error.empty()) continue;
        const Holders holders(netlist, file);
        const IncludedRead& read = file.read;
        const std::size_t first = out.size();
        std::map<const SubcktDef*, std::size_t> by_def;
        std::vector<std::vector<DefLine>> def_lines; // of the parasitic lines, by group
        for (std::uint32_t index = 0; index < read.blocks.size(); ++index) {
            const IncludedBlock& block = read.blocks[index];
            for (const SubcktDef* def : holders.of(block.def)) {
                const auto added = by_def.emplace(def, out.size());
                if (added.second) {
                    out.emplace_back(def, file);
                    def_lines.emplace_back();
                }
                out[added.first->second].add_block(index);
                std::vector<DefLine>& lines = def_lines[added.first->second - first];
                if (block.def != kNoDefLine &&
                    std::find(lines.begin(), lines.end(), block.def) == lines.end()) {
                    lines.push_back(block.def);
                }
            }
        }
        for (std::size_t k = first; k < out.size(); ++k) {
            for (const DefLine line : def_lines[k - first]) {
                const auto named = read.prefixes.find(line);
                if (named == read.prefixes.end()) continue;
                for (std::size_t p = 0; p < named->second.size(); ++p) {
                    out[k].prefixes_.add(named->second.name(p));
                }
            }
        }
    }
    return out;
}

void ParasiticLines::index_names() {
    by_name.clear();
    by_name.reserve(lines.size());
    for (std::uint32_t k = 0; k < lines.size(); ++k) {
        by_name.emplace_back(hash_ignore_case(words(lines[k]).name), k);
    }
    std::sort(by_name.begin(), by_name.end());
}

const ParasiticLine* ParasiticLines::named(string_view name, const IncludedDspf& dspf) const {
    const std::uint64_t hash = hash_ignore_case(name);
    auto at = std::lower_bound(by_name.begin(), by_name.end(), std::make_pair(hash, 0u));
    for (; at != by_name.end() && at->first == hash; ++at) {
        const ParasiticLine& line = lines[at->second];
        if (dspf.holds_file_block(line.block) && equals_ignore_case(words(line).name, name)) {
            return &line;
        }
    }
    return nullptr;
}

bool read_parasitics(const IncludedFile& file, ParasiticLines& lines, ReadError& error) {
    const Source& source = file.read.source;
    lines = ParasiticLines{};
    // the lines that the load counted; their words are at most the file
    std::uint64_t count = 0;
    for (const IncludedBlock& block : file.read.blocks) {
        if (!block.net.unchecked) count += block.net.r.count + block.net.c.count;
    }
    lines.lines.reserve(static_cast<std::size_t>(count));
    lines.text.reserve(static_cast<std::size_t>(source.stamp.size));
    Lines read;
    if (!source.lines_at(LineStart{}, Ahead::Thread, read, error)) return false;
    LinesSink sink(lines);
    if (!Scanner(source.facts, sink).run(read)) {
        error.message = read.error();
        return false;
    }
    return source.stamp.check(source.path, error);
}

bool read_statement(const IncludedFile& file, const ParasiticLine& line, std::string& text,
                    ReadError& error) {
    const Source& source = file.read.source;
    text.clear();
    Lines read;
    const LineStart start = file.read.blocks[line.block].net.at;
    if (!source.lines_at(start, Ahead::No, read, error)) return false;
    StatementSink sink(line.line, text);
    if (!Scanner(source.facts, sink).run(read, line.block, line.block)) {
        error.message = read.error();
        return false;
    }
    return source.stamp.check(source.path, error);
}

} // namespace spice::dspf
