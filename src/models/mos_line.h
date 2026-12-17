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

enum class SizeKey : std::uint8_t { L, W, Nf, Wnflag, Nfin, Wsheet, M, Other };

// The parser takes the last word that is not a number as the model name;
// HSPICE reads `M1 d g s b nch pl pw` with the model `nch` and L=pl, W=pw.
// So the model name is one of the "words": the fourth node, the nodes after
// it and the parser's model name. The words after the model name are values.
// Rules measured on HSPICE: golden/NOTES.md, "Probes for the merge of the
// two parser branches" and "Rules that the code now follows".
class MosLine {
  public:
    // `names_model`: whether a word (lower case) names a model on the
    // instance path. The model is the first word after the fourth node that
    // names one, else the fourth word if it does, else the last word (so the
    // error names it).
    MosLine(const ElementLine& line, const std::function<bool(const std::string&)>& names_model);

    const ElementLine& line() const { return line_; }
    std::string_view model_name() const { return word(model_); }

    // The words before the model name (3 or more).
    std::size_t nodes() const { return 3 + model_; }
    std::string_view node(std::size_t k) const;

    // False with the error of a line that HSPICE stops at: too many nodes,
    // or a fifth word that starts with a digit before the model name.
    bool check(SelectError& error) const;

    // False with `error` when a value cannot be computed, or when HSPICE
    // stops at the size.
    bool size(const ParamScope& scope, const ModelOptions& options, Size& out,
              SelectError& error) const;

    // Every value that `size` can read: the size parameters (`l=`, `w=`,
    // ...), then the places after the model name.
    std::vector<ValueRef> size_values() const;

    // After the model name.
    std::size_t places() const { return words_after() + m_.positional.size(); }
    // The place `position` after the model name (L, W, AD, AS, PD, PS, NRD,
    // NRS). False when it gives no value: there is none, or a bare `OFF`.
    bool value_at(std::size_t position, ValueRef& out) const;
    // Where the place `position` is written (`position < places()`).
    Span place_text(std::size_t position) const;

  private:
    std::string_view word(std::size_t k) const { return line_.text(words_[k]); }
    std::size_t words_after() const { return words_.size() - 1 - model_; }
    // The `key=value` parameters before the place `position` on the line.
    std::size_t keys_before(std::size_t position) const;
    // The parameter `key`, which the place `position` can also give (unless
    // kNoPlace).
    bool param(SizeKey key, std::size_t position, ValueRef& out) const;

    const ElementLine& line_;
    const Mosfet& m_;
    std::vector<Span> words_;
    std::vector<SizeKey> keys_; // of each `key=value` parameter of the line
    std::uint32_t keys_set_ = 0; // a bit for each SizeKey in `keys_`
    std::size_t model_ = 0;     // the index of the model name in `words_`
};

} // namespace spice
