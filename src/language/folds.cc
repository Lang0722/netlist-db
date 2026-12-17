// The folds of a text from its statements, with the blocks of the parser:
// `.subckt`, `.lib <section>`, `.data` and `.prot` blocks, each branch of an
// `.if` (`.elseif` and `.else` close one branch and open the next), and each
// run of an `.alter` (to the next `.alter` or `.end`).
#include "language/folds.h"

#include <algorithm>
#include <tuple>
#include <utility>

#include "language/statements.h"

namespace spice::language {

namespace {

// A block of the folds: those of statements.h, and the run of an `.alter`
enum class Run { Subckt, Lib, If, Data, Prot, Alter };

bool run_of(Block block, Run& run) {
    switch (block) {
    case Block::Subckt: run = Run::Subckt; return true;
    case Block::Lib: run = Run::Lib; return true;
    case Block::If: run = Run::If; return true;
    case Block::Data: run = Run::Data; return true;
    case Block::Prot: run = Run::Prot; return true;
    case Block::None: return false;
    }
    return false;
}

class Folder {
  public:
    void statement(const Statement& s);
    std::vector<Fold> end(const TextStatements& text);

  private:
    void add(std::uint32_t start, std::uint32_t end, FoldKind kind, std::uint32_t depth = 0) {
        if (end > start) folds_.push_back({start, end, kind, depth});
    }
    bool is_open(Run run) const {
        return std::any_of(open_.begin(), open_.end(),
                           [&](const auto& block) { return block.first == run; });
    }

    std::vector<std::pair<Run, std::uint32_t>> open_; // each with its first line
    std::vector<Fold> folds_;
};

void Folder::statement(const Statement& s) {
    add(s.first, s.last, FoldKind::Statement);
    const std::string& command = s.command;
    bool branch = command == "elseif" || command == "else";
    // HSPICE refuses an `.alter` inside a subckt
    bool alter = command == "alter" && !is_open(Run::Subckt);

    Run closes{};
    if (run_of(s.closes, closes) || branch || alter || command == "end") {
        if (branch) closes = Run::If;
        if (alter || command == "end") closes = Run::Alter;
        auto innermost = std::find_if(open_.rbegin(), open_.rend(),
                                      [&](const auto& block) { return block.first == closes; });
        if (innermost != open_.rend()) {
            // (the blocks left open inside it end here too)
            std::size_t at = static_cast<std::size_t>(open_.rend() - innermost) - 1;
            for (std::size_t depth = open_.size(); depth-- > at;) {
                add(open_[depth].second, s.first == 0 ? 0 : s.first - 1, FoldKind::Block,
                    static_cast<std::uint32_t>(depth));
            }
            open_.resize(at);
        }
    }
    Run opens{};
    if (run_of(s.opens, opens) || branch || alter) {
        if (branch) opens = Run::If;
        if (alter) opens = Run::Alter;
        open_.push_back({opens, s.first});
    }
}

std::vector<Fold> Folder::end(const TextStatements& text) {
    for (std::size_t depth = open_.size(); depth-- > 0;) {
        add(open_[depth].second, text.last_line, FoldKind::Block,
            static_cast<std::uint32_t>(depth));
    }
    const std::vector<std::uint32_t>& comments = text.comments;
    for (std::size_t first = 0; first < comments.size();) {
        std::size_t last = first;
        while (last + 1 < comments.size() && comments[last + 1] == comments[last] + 1) ++last;
        add(comments[first], comments[last], FoldKind::Comment);
        first = last + 1;
    }
    // Of the folds that start on one line, the longest; of two that are the
    // same, the block
    auto rank = [](const Fold& fold) {
        return std::make_tuple(fold.start, fold.end, fold.kind == FoldKind::Block);
    };
    std::stable_sort(folds_.begin(), folds_.end(),
                     [&](const Fold& a, const Fold& b) { return rank(a) > rank(b); });
    std::vector<Fold> kept;
    for (const Fold& fold : folds_) {
        if (kept.empty() || kept.back().start != fold.start) kept.push_back(fold);
    }
    std::reverse(kept.begin(), kept.end());
    return kept;
}

} // namespace

std::vector<Fold> folds_of(std::string text) {
    TextStatements statements = read_statements(std::move(text));
    Folder folder;
    for (const Statement& s : statements.statements) folder.statement(s);
    return folder.end(statements);
}

std::vector<Fold> within(std::vector<Fold> folds, std::size_t limit) {
    if (folds.size() <= limit) return folds;
    std::vector<bool> kept(folds.size(), false);
    std::size_t left = limit;
    std::vector<std::tuple<std::uint32_t, std::uint32_t, std::size_t>> blocks;
    std::vector<std::pair<std::uint32_t, std::size_t>> others; // (length, index)
    for (std::size_t at = 0; at < folds.size(); ++at) {
        const Fold& fold = folds[at];
        if (fold.kind == FoldKind::Block) {
            blocks.emplace_back(fold.depth, fold.start, at);
        } else {
            others.emplace_back(fold.end - fold.start, at);
        }
    }
    std::sort(blocks.begin(), blocks.end());
    for (std::size_t k = 0; k < blocks.size() && left > 0; ++k, --left) {
        kept[std::get<2>(blocks[k])] = true;
    }
    std::sort(others.begin(), others.end(), [](const auto& a, const auto& b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    });
    for (std::size_t first = 0; first < others.size();) {
        std::size_t same = first;
        while (same < others.size() && others[same].first == others[first].first) ++same;
        if (same - first > left) break;
        for (std::size_t k = first; k < same; ++k) kept[others[k].second] = true;
        left -= same - first;
        first = same;
    }
    std::vector<Fold> chosen;
    for (std::size_t at = 0; at < folds.size(); ++at) {
        if (kept[at]) chosen.push_back(folds[at]);
    }
    return chosen;
}

} // namespace spice::language
