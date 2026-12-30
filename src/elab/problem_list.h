// The problems of a circuit while the walk reads it: each one once, with the lines and the
// instances that have it. The rule for two problems that are one: ElabProblem.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "spice/circuit.h"
#include "spice/count.h"
#include "spice/netlist.h"
#include "text/digest.h"

namespace spice {

// What can define a name that `netlist` does not define, for the end of a message; empty when the
// whole deck was read
std::string can_define_it(const Netlist& netlist);

class ProblemList {
  public:
    explicit ProblemList(const Netlist& netlist);

    // The problems of the lines of a level, in the order met
    struct OfLine {
        std::uint32_t problem = 0; // its number
        std::uintptr_t place = 0;  // of the line, or of the statement
        const ElementLine* line = nullptr;
    };
    using OfLevel = std::vector<OfLine>;

    // A problem of a line or a statement of the level that has the problems `level`
    void add(ElabProblem problem, OfLevel& level);
    // One that is of no cell, such as that of a model card: each place counts once, or not when
    // the root does not reach it.
    void add_once(ElabProblem problem, bool is_reached);
    // The problems `level` are those of the new cell `id` of `def`.
    void add_cell(CellId id, const SubcktDef* def, OfLevel level);
    // All of them, when each cell has these `copies` in the circuit
    std::vector<ElabProblem> take(const std::vector<Count>& copies);

  private:
    struct OfCell {
        std::uint32_t problem = 0;
        CellId cell = 0;
        const SubcktDef* def = nullptr;
        std::size_t lines = 0;
        const ElementLine* first = nullptr;
    };

    struct Once {
        std::uint32_t problem = 0;
        std::uintptr_t place = 0;
        bool is_reached = true;
    };

    // The number of the known problem that `problem` repeats, or that of a new one
    std::uint32_t number(ElabProblem problem);

    const std::string can_define_it_;
    const bool has_encrypted_;
    std::vector<ElabProblem> problems_;
    std::unordered_map<Digest::Value, std::uint32_t, Digest::Hash> numbers_;
    std::vector<OfCell> cells_;
    std::vector<Once> once_;
};

} // namespace spice
