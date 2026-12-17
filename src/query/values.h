// The values that the answers give, each with its chain and caveats: an
// evaluation of the engine at a level of a found path, with a Trace
// (spice/eval.h). The steps of the trace are the chain; its notes, the
// `.alter` runs and the sweeps that change a definition are the caveats.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "hier/path.h"
#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

// The text of `span` on one line, as the answers show what is written
std::string written(const SourceFile& file, Span span);

class Values {
  public:
    // `session` and `found` must outlive this; the caller holds the readers
    // of the session (Session::with_readers).
    Values(const Session& session, const FoundPath& found);

    // `name` as the level `level` of the path reads it. Its chain starts with
    // the definition that wins; `winner` gets where it is written.
    Resolved param(std::size_t level, std::string_view name, Origin* winner = nullptr) const;
    // A value written on a line, a text of `kind`, evaluated at the level
    // `level`. Its chain starts with `step`, the value itself.
    Resolved value(std::size_t level, ValueRef value, Origin::Kind kind,
                   const ChainStep& step) const;
    // The DC value of `line`, a V or I line with a transient function and no
    // DC value, at the level `level`: its function at t=0 (elab/source_t0.h).
    // Its chain starts with `step`, the function.
    Resolved at_t0(std::size_t level, const ElementLine& line, const ChainStep& step) const;
    // No value, for the reason `why`; the chain is `step` when there is one
    static Resolved failed(std::string name, std::string why, const ChainStep* step = nullptr);

    // The `m` expressions of the X lines that make the levels up to `last`,
    // whose value is zero or less: HSPICE rejects them (golden `m_expr_zero`,
    // `hier_m_zero`). Each is evaluated in the scope of its line (golden
    // `ovr_scope_more_local`).
    std::vector<std::string> multiplier_caveats(std::size_t last) const;

    // The level `level` as ChainStep::scope names it
    const std::string& scope(std::size_t level) const { return scopes_[level]; }
    const Session& session() const { return session_; }
    const FoundPath& found() const { return found_; }

  private:
    struct Read; // one evaluation, with its trace

    void answer(const Read& read, Resolved& out) const;
    ChainStep step_of(const TraceStep& step) const;
    std::string function_text(const TraceStep& step) const;
    std::vector<std::string> definition_caveats(const TraceStep& step) const;
    std::string temper_source(const Origin& origin) const;

    const Session& session_;
    const FoundPath& found_;
    std::vector<std::string> scopes_;
};

} // namespace spice::query
