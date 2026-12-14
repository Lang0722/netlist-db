// A MOSFET line as the selector reads it: which word is the model name,
// the values after it, and the size of the transistor.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

#include "models/bin_rules.h"
#include "models/options.h"
#include "spice/eval.h"
#include "spice/models.h"
#include "spice/netlist.h"

namespace spice {

// The parameters of a MOSFET line that give its size
enum class SizeKey : std::uint8_t { L, W, Nf, Wnflag, Nfin, Wsheet, M, Other };

// A MOSFET line as the selector reads it.
//
// The parser takes the last word that is not a number as the model name,
// so in `M1 d g s b nch pl pw` it takes `pw`, with `nch` and `pl` in the
// place of nodes. HSPICE reads that line with `nch` as the model, and the
// parameters `pl` and `pw` as L and W. So the model name is one of the
// "words" of the line: the fourth node, the other nodes after it, and the
// word that the parser took as the model name. The words after the model
// name are values.
class MosLine {
  public:
    // How HSPICE reads `line`, with `names_model` saying whether a word (in
    // lower case) names a model on the instance path. The model name is the
    // first word after the fourth node that names a model, else the fourth
    // word if it names one, else the last word (so the error names it).
    MosLine(const ElementLine& line, const std::function<bool(const std::string&)>& names_model);

    std::string_view model_name() const { return words_[model_]; }

    // The error of a line that HSPICE stops at: too many nodes, or a fifth
    // word that starts with a digit before the model name. False with
    // `error`.
    bool check(SelectError& error) const;

    // The size of the MOSFET, with its values computed in `scope`. False
    // with `error` when a value cannot be computed, or when HSPICE stops
    // at the size.
    bool size(const ParamScope& scope, const ModelOptions& options, Size& out,
              SelectError& error) const;

  private:
    std::size_t nodes() const { return 3 + model_; }
    std::size_t words_after() const { return words_.size() - 1 - model_; }
    bool value_at(std::size_t position, ValueRef& out) const;
    bool param(SizeKey key, bool has_position, std::size_t position, ValueRef& out) const;

    const ElementLine& line_;
    const Mosfet& m_;
    std::vector<std::string_view> words_;
    std::vector<SizeKey> keys_; // what each `key=value` parameter of the line sets
    std::size_t model_ = 0; // the place of the model name in `words_`
};

} // namespace spice
