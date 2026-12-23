#include "elab/problem_list.h"

#include <algorithm>
#include <map>

#include "text/chars.h"

namespace spice {

namespace {

// Whether the problem is that of a thing that the lines name, not that of a line
bool is_shared(ElabProblem::Kind kind) {
    using Kind = ElabProblem::Kind;
    switch (kind) {
    case Kind::UndefinedParam:
    case Kind::UndefinedFunction:
    case Kind::OverrideSelf:
    case Kind::MissingModel:
    case Kind::BinLimits:
    case Kind::InductorLevel:
    case Kind::MissingSubckt:
    case Kind::NotInCircuit: return true;
    default: return false;
    }
}

std::uintptr_t place_of(const ElabProblem& problem) {
    return reinterpret_cast<std::uintptr_t>(problem.file->text.data() + problem.at.start);
}

} // namespace

std::uint32_t ProblemList::number(ElabProblem problem) {
    Digest digest;
    digest.add(static_cast<std::uint64_t>(problem.kind));
    digest.add(ascii_lower(problem.message));
    if (!is_shared(problem.kind)) digest.add(place_of(problem));
    const auto next = static_cast<std::uint32_t>(problems_.size());
    const auto [known, is_new] = numbers_.emplace(digest.value(), next);
    if (is_new) {
        problem.lines = 0;
        problem.count = 0;
        problems_.push_back(std::move(problem));
    }
    return known->second;
}

void ProblemList::add(ElabProblem problem, OfLevel& level) {
    const std::uintptr_t place = place_of(problem);
    level.emplace_back(number(std::move(problem)), place);
}

void ProblemList::add_once(ElabProblem problem) {
    ElabProblem& known = problems_[number(std::move(problem))];
    known.lines += 1;
    known.count = add_counts(known.count, 1);
}

void ProblemList::add_cell(CellId id, const SubcktDef* def, OfLevel level) {
    std::sort(level.begin(), level.end());
    level.erase(std::unique(level.begin(), level.end()), level.end());
    for (std::size_t k = 0; k < level.size();) {
        const std::uint32_t problem = level[k].first;
        const std::size_t first = k;
        while (k < level.size() && level[k].first == problem) ++k;
        cells_.push_back(OfCell{problem, id, def, k - first});
    }
}

std::vector<ElabProblem> ProblemList::take(const std::vector<Count>& copies) {
    // The cells of one definition have the same lines, but for their `.if` branches.
    std::map<std::pair<std::uint32_t, const SubcktDef*>, std::size_t> lines;
    for (const OfCell& at : cells_) {
        Count& count = problems_[at.problem].count;
        count = add_counts(count, multiply_counts(copies[at.cell], at.lines));
        std::size_t& most = lines[{at.problem, at.def}];
        most = std::max(most, at.lines);
    }
    for (const auto& [at, most] : lines) problems_[at.first].lines += most;
    return std::move(problems_);
}

} // namespace spice
