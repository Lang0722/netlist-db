// The levels, contexts, element lines and model cards that the lookups read.
#include "language/reader.h"

#include <algorithm>
#include <string>
#include <utility>

#include "dspf/files.h"
#include "hier/instance.h"
#include "query/written.h"
#include "text/chars.h"

namespace spice::language {

namespace {

// The callee name of an X line
std::string_view callee_of(const ElementLine& line) {
    return line.text(line.subckt_call().subckt);
}

} // namespace

Reader::Reader(const LanguageDeck& deck) : deck_(deck) {
    const editor::Document& document = deck.document();
    if (deck.deck() != nullptr) {
        const Deck& parsed = *deck.deck();
        for (std::size_t f = 0; f < parsed.files.size(); ++f) {
            files_.emplace(parsed.files[f].get(), static_cast<std::uint32_t>(f));
        }
    }
    for (std::size_t k = 0; k < document.sources.size(); ++k) {
        const editor::LevelSource& source = document.sources[k];
        levels_.emplace(source.level, static_cast<std::uint32_t>(k));
    }
    for (std::size_t k = 0; k < document.subckts.size(); ++k) {
        if (document.subckts[k] != nullptr) {
            defs_.emplace(document.subckts[k], static_cast<std::uint32_t>(k));
        }
    }
}

void Reader::begin_answer() { facts_ = deck_.facts(); }

std::string_view Reader::text(std::uint32_t file, Span span) const {
    std::string_view text = document().files[file].text;
    if (span.start >= text.size()) return {};
    return text.substr(span.start, span.len);
}

// ------------------------------------------------------------------ levels

std::uint32_t Reader::cell_of(std::uint32_t level) const {
    const editor::Document& document = this->document();
    while (document.sources[level].block != nullptr) level = document.levels[level].parent;
    return level;
}

std::vector<const Level*> Reader::branches_of(std::uint32_t level) const {
    const editor::Document& document = this->document();
    std::vector<const Level*> found;
    while (document.sources[level].block != nullptr) {
        found.push_back(document.sources[level].level);
        level = document.levels[level].parent;
    }
    std::reverse(found.begin(), found.end());
    return found;
}

std::uint32_t Reader::level_of(const Level& level) const { return levels_.at(&level); }

std::uint32_t Reader::level_at(std::uint32_t file, std::size_t offset) const {
    const editor::File& f = document().files[file];
    const editor::LevelExtent* inner = nullptr;
    for (const editor::LevelExtent& extent : f.extents) {
        if (offset < extent.start || offset >= extent.end) continue;
        if (inner == nullptr || extent.end - extent.start < inner->end - inner->start) {
            inner = &extent;
        }
    }
    return inner != nullptr ? inner->level : f.level;
}

std::uint32_t Reader::def_at(std::uint32_t file, std::size_t offset) {
    const editor::Document& document = this->document();
    if (defs_by_file_.empty()) {
        defs_by_file_.resize(document.files.size());
        for (std::uint32_t def = 0; def < document.defs.size(); ++def) {
            defs_by_file_[document.defs[def].file].push_back(def);
        }
        for (std::vector<std::uint32_t>& defs : defs_by_file_) {
            std::stable_sort(defs.begin(), defs.end(), [&](std::uint32_t a, std::uint32_t b) {
                return document.defs[a].name.start < document.defs[b].name.start;
            });
        }
    }
    const std::vector<std::uint32_t>& defs = defs_by_file_[file];
    auto after = std::upper_bound(defs.begin(), defs.end(), offset,
                                  [&](std::size_t at, std::uint32_t def) {
                                      return at < document.defs[def].name.start;
                                  });
    if (after == defs.begin()) return editor::kNone;
    const editor::NameDef& found = document.defs[*(after - 1)];
    return offset <= found.name.start + found.name.len ? *(after - 1) : editor::kNone;
}

std::uint32_t Reader::file_of(const SourceFile* file) const { return files_.at(file); }

std::uint32_t Reader::def_of(const SubcktDef& def) const { return defs_.at(&def); }

const Netlist& Reader::netlist_of(std::uint32_t level) const {
    return deck_.netlist(document().sources[level].netlist);
}

// ---------------------------------------------------------------- contexts

bool Reader::needs_facts(std::uint32_t level) const {
    const editor::LevelSource& cell = document().sources[cell_of(level)];
    return deck_.session() != nullptr && cell.subckt != nullptr && cell.netlist == 0 &&
           cell.alter == 0;
}

Contexts& Reader::contexts(std::uint32_t level) {
    bool with_facts = needs_facts(level) && facts_ != nullptr;
    auto known = contexts_.find(level);
    if (known != contexts_.end() && known->second.with_facts == with_facts) return known->second;
    Contexts& found = contexts_[level];
    found = Contexts();
    found.with_facts = with_facts;
    read_contexts(level, found);
    return found;
}

void Reader::read_contexts(std::uint32_t level, Contexts& found) {
    std::uint32_t cell = cell_of(level);
    const editor::LevelSource& source = document().sources[cell];
    const Netlist& netlist = deck_.netlist(source.netlist);
    const Run& base = run(source.netlist, source.alter);
    if (source.subckt == nullptr) {
        found.how = How::TopLevel;
        found.list.push_back(run_context(base));
    }
    if (source.subckt != nullptr && found.with_facts) {
        std::size_t budget = kMaxSearch;
        std::vector<const SubcktDef*> open;
        std::vector<std::vector<Step>> paths = chains(*source.subckt, kMaxPaths + 1, budget, open);
        found.more = paths.size() > kMaxPaths;
        if (found.more) paths.resize(kMaxPaths);
        for (const std::vector<Step>& path : paths) {
            std::unique_ptr<Context> context = run_context(base);
            bool binds = true;
            for (const Step& step : path) {
                // (a line of a definition binds by the instance it is read in)
                binds = binds && find_subckt(context->path, callee_of(*step.line)) == step.def;
                if (binds) enter(*context, *step.def, step.line);
            }
            if (binds) found.list.push_back(std::move(context));
        }
        if (!found.list.empty()) found.how = How::Instances;
    }
    if (source.subckt != nullptr && found.list.empty()) {
        found.how = How::Written;
        found.more = false;
        std::unique_ptr<Context> context = run_context(base);
        for (const SubcktDef* parent : text_parents(*source.subckt)) {
            enter(*context, *parent, nullptr);
        }
        enter(*context, *source.subckt, nullptr);
        found.list.push_back(std::move(context));
    }
    std::vector<const Level*> branches = branches_of(level);
    for (std::unique_ptr<Context>& context : found.list) {
        take_branches(*context, branches, netlist);
    }
}

std::vector<std::vector<Step>> Reader::chains(const SubcktDef& def, std::size_t max,
                                              std::size_t& budget,
                                              std::vector<const SubcktDef*>& open) {
    std::vector<std::vector<Step>> found;
    if (budget == 0 || std::find(open.begin(), open.end(), &def) != open.end()) return found;
    --budget;
    open.push_back(&def);
    for (const Caller& caller : callers(def)) {
        if (found.size() >= max) break;
        Step step{caller.line, &def};
        if (caller.owner == nullptr) {
            found.push_back({step});
            continue;
        }
        for (std::vector<Step>& chain : chains(*caller.owner, max - found.size(), budget, open)) {
            chain.push_back(step);
            found.push_back(std::move(chain));
        }
    }
    open.pop_back();
    return found;
}

const std::vector<Caller>& Reader::callers(const SubcktDef& def) {
    const HierFacts* facts = facts_;
    if (!have_callers_ && facts != nullptr) {
        have_callers_ = true;
        for (const HierFacts::XLine& x : facts->x_lines) {
            for (const HierFacts::Binding& binding : x.bindings) {
                if (binding.def != nullptr && binding.count > 0) {
                    callers_[binding.def].push_back(Caller{x.line, x.owner});
                }
            }
        }
        // The top level first, then in the order of `all_definitions`
        auto rank = [&](const Caller& caller) {
            return caller.owner == nullptr ? 0 : 1 + facts->definition_index.at(caller.owner);
        };
        for (auto& entry : callers_) {
            std::stable_sort(entry.second.begin(), entry.second.end(),
                             [&](const Caller& a, const Caller& b) { return rank(a) < rank(b); });
        }
    }
    return callers_[&def];
}

Run& Reader::run(std::size_t netlist, std::size_t alter) {
    for (auto& known : runs_) {
        if (known.first == std::make_pair(netlist, alter)) return *known.second;
    }
    runs_.emplace_back(std::make_pair(netlist, alter), make_run(deck_.netlist(netlist), alter));
    return *runs_.back().second;
}

// ------------------------------------------------------------ what is read

const ElementLine* Reader::element_at(std::uint32_t level, std::uint32_t file,
                                      std::size_t offset) const {
    const std::vector<editor::ElementAt>& lines = document().files[file].elements;
    auto after = std::upper_bound(
        lines.begin(), lines.end(), offset,
        [](std::size_t at, const editor::ElementAt& line) { return at < line.start; });
    // (the lines of other levels in between are those of a subckt body)
    while (after != lines.begin()) {
        --after;
        if (after->level == level) return after->line;
    }
    return nullptr;
}

std::vector<const Item<Model>*> Reader::mos_cards(Context& context, std::uint32_t level,
                                                  std::string_view name) {
    std::string key = ascii_lower(name);
    auto cards_in = [&](Selector& models) -> std::vector<const Item<Model>*> {
        for (std::size_t k = context.path.size(); k-- > 0;) {
            PathLevel& at = context.path[k];
            if (at.models == nullptr) models.enter(at);
            auto exact = at.models->exact.find(key);
            if (exact != at.models->exact.end()) return {exact->second};
            auto bins = at.models->bins.find(key);
            if (bins == at.models->bins.end()) continue;
            std::vector<const Item<Model>*> cards;
            for (const Bin& bin : bins->second) cards.push_back(bin.model);
            return cards;
        }
        return {};
    };
    std::size_t netlist = document().sources[level].netlist;
    if (netlist == 0) {
        return session().with_readers(
            [&](query::Readers& readers) { return cards_in(readers.models); });
    }
    if (selectors_.size() <= netlist) selectors_.resize(netlist + 1);
    if (selectors_[netlist] == nullptr) {
        const Run& first = run(netlist, 0);
        selectors_[netlist] =
            std::make_unique<Selector>(deck_.netlist(netlist).top, first.top.active.branches);
    }
    return cards_in(*selectors_[netlist]);
}

LineCard Reader::line_card(const InstancePath& path, RecordKind kind, std::string_view name) {
    return session().with_readers(
        [&](query::Readers& readers) { return readers.cards.line_card(path, kind, name); });
}

RclReading Reader::rcl_line(const InstancePath& path, const ElementLine& line) {
    return session().with_readers(
        [&](query::Readers& readers) { return read_rcl_line(line, path, readers.cards); });
}

const Item<Model>* Reader::find_card(const InstancePath& path, std::string_view name,
                                     std::size_t& level) {
    return session().with_readers(
        [&](query::Readers& readers) { return readers.cards.find(path, name, level); });
}

bool Reader::parasitic_at(std::uint32_t file, std::uint32_t line, std::string& name,
                          std::size_t& column) const {
    return session().with_readers([&](query::Readers& readers) {
        for (const dspf::IncludedFile& included : readers.dspf.included_files()) {
            auto known = files_.find(included.file);
            if (known == files_.end() || known->second != file) continue;
            dspf::ReadError error;
            const dspf::ParasiticLines* lines = readers.dspf.parasitics(included, error);
            if (lines == nullptr) return false;
            // (the lines of a file count from 1)
            auto at = std::lower_bound(
                lines->lines.begin(), lines->lines.end(), line + 1,
                [](const dspf::ParasiticLine& each, std::uint32_t l) { return each.line < l; });
            if (at == lines->lines.end() || at->line != line + 1) return false;
            name = std::string(lines->words(*at).name);
            column = at->column;
            return !name.empty();
        }
        return false;
    });
}

const ConnectJoins& Reader::joins(std::uint32_t cell) {
    auto known = joins_.find(cell);
    if (known != joins_.end()) return known->second;
    const editor::LevelSource& source = document().sources[cell];
    std::vector<const Item<Connect>*> statements;
    auto add = [&](const Item<Connect>& item, bool) { statements.push_back(&item); };
    query::for_each_written(*source.level, &Level::connects, &BlockPlace::connects, add);
    std::vector<std::string_view> used;
    // A node that no line uses has no place to answer for: every name is used.
    for (const Item<Connect>* statement : statements) {
        used.push_back(statement->text((*statement)->node1));
        used.push_back(statement->text((*statement)->node2));
    }
    ConnectJoins joins = join_nodes(statements, port_names(source.subckt), used);
    return joins_.emplace(cell, std::move(joins)).first->second;
}

const GlobalNets& Reader::globals(std::uint32_t level) {
    const std::vector<editor::LevelSource>& sources = document().sources;
    const std::size_t netlist = sources[level].netlist;
    auto known = globals_.find(netlist);
    if (known != globals_.end()) return known->second;
    // The top level, its branches and its later runs, as written
    std::vector<const Level*> levels;
    ConnectJoins first_run;
    for (std::uint32_t k = 0; k < sources.size(); ++k) {
        if (sources[k].netlist != netlist || sources[cell_of(k)].subckt != nullptr) continue;
        levels.push_back(sources[k].level);
        if (cell_of(k) == k && sources[k].alter == 0) first_run = joins(k);
    }
    return globals_.emplace(netlist, global_nets(levels, first_run)).first->second;
}

} // namespace spice::language
