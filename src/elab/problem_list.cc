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
    case Kind::WrongModel:
    case Kind::BinLimits:
    case Kind::InductorLevel:
    case Kind::FileTwice:
    case Kind::MissingSubckt:
    case Kind::NotInCircuit: return true;
    default: return false;
    }
}

// Whether a definition removes the problem
bool is_missing_name(ElabProblem::Kind kind) {
    using Kind = ElabProblem::Kind;
    switch (kind) {
    case Kind::UndefinedParam:
    case Kind::UndefinedFunction:
    case Kind::OverrideSelf:
    case Kind::MissingModel:
    case Kind::MissingDevice:
    case Kind::MissingSubckt: return true;
    default: return false;
    }
}

std::uintptr_t place_of(const ElabProblem& problem) {
    return reinterpret_cast<std::uintptr_t>(problem.file->text.data() + problem.at.start);
}

} // namespace

std::string can_define_it(const Netlist& netlist) {
    if (netlist.has_encrypted) {
        return "; encrypted text, which is not read, can define it";
    }
    if (netlist.has_unread) {
        return "; a file or a statement that could not be read can define it";
    }
    return "";
}

ProblemList::ProblemList(const Netlist& netlist)
    : can_define_it_(can_define_it(netlist)), has_encrypted_(netlist.has_encrypted) {}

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
        if (problem.is_error && is_missing_name(problem.kind)) {
            problem.message += can_define_it_;
            problem.is_error = !has_encrypted_;
        }
        problems_.push_back(std::move(problem));
    }
    return known->second;
}

void ProblemList::add(ElabProblem problem, OfLevel& level) {
    OfLine one{0, place_of(problem), problem.line};
    one.problem = number(std::move(problem));
    level.push_back(one);
}

void ProblemList::add_once(ElabProblem problem, bool is_reached) {
    const std::uintptr_t place = place_of(problem);
    once_.push_back(Once{number(std::move(problem)), place, is_reached});
}

void ProblemList::add_cell(CellId id, const SubcktDef* def, OfLevel level) {
    std::unordered_map<std::uint32_t, const ElementLine*> firsts;
    for (const OfLine& one : level) firsts.emplace(one.problem, one.line);
    const auto key = [](const OfLine& one) { return std::make_pair(one.problem, one.place); };
    std::sort(level.begin(), level.end(),
              [&](const OfLine& a, const OfLine& b) { return key(a) < key(b); });
    level.erase(std::unique(level.begin(), level.end(),
                            [&](const OfLine& a, const OfLine& b) { return key(a) == key(b); }),
                level.end());
    for (std::size_t k = 0; k < level.size();) {
        const std::uint32_t problem = level[k].problem;
        const std::size_t first = k;
        while (k < level.size() && level[k].problem == problem) ++k;
        cells_.push_back(OfCell{problem, id, def, k - first, firsts[problem]});
    }
}

std::vector<ElabProblem> ProblemList::take(const std::vector<Count>& copies) {
    const auto add_count = [&](std::uint32_t problem, Count more) {
        problems_[problem].count = add_counts(problems_[problem].count, more);
    };
    for (const OfCell& at : cells_) {
        add_count(at.problem, multiply_counts(copies[at.cell], at.lines));
        problems_[at.problem].cells.push_back({at.cell, at.first});
    }
    // By the problem and the place: whether the root reaches it
    std::map<std::pair<std::uint32_t, std::uintptr_t>, bool> once;
    for (const Once& at : once_) {
        bool& is_reached = once[{at.problem, at.place}];
        is_reached = is_reached || at.is_reached;
    }
    for (const auto& [at, is_reached] : once) add_count(at.first, is_reached ? 1 : 0);

    // The lines that the root reaches, or all when it reaches none
    const auto counts = [&](std::uint32_t problem, bool is_reached) {
        return is_reached || problems_[problem].count == 0;
    };
    // The cells of one definition have the same lines, but for their `.if` branches.
    std::map<std::pair<std::uint32_t, const SubcktDef*>, std::size_t> lines;
    for (const OfCell& at : cells_) {
        if (!counts(at.problem, copies[at.cell] > 0)) continue;
        std::size_t& most = lines[{at.problem, at.def}];
        most = std::max(most, at.lines);
    }
    for (const auto& [at, most] : lines) problems_[at.first].lines += most;
    for (const auto& [at, is_reached] : once) {
        if (counts(at.first, is_reached)) ++problems_[at.first].lines;
    }
    return std::move(problems_);
}

} // namespace spice
