//! Why a value has none, and what its computation met that makes it
//! depend on where the evaluation started (so that it is not memoized).

use super::{fmt::short_numbers, index::DefAt};
use netlist_expr::EvalError;
use std::fmt;

/// A definition at the level its text is evaluated at: the identity of an
/// evaluation of a name.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub(super) struct DefKey {
    pub(super) at: DefAt,
    pub(super) level: usize,
}

/// Why a value has none.
#[derive(Debug, Clone)]
pub(super) enum Fail {
    /// A cycle of names. `closes_at`: the `X`-line override where it
    /// closes, the first one on its line among the overrides of the cycle
    /// (`super::resolver::Resolver::resolve` evaluates its text one level
    /// up); `None` when the cycle has no override.
    Cycle {
        why: String,
        closes_at: Option<DefKey>,
    },
    /// A limit of the budget of the call stopped the evaluation.
    Limit(&'static str),
    /// Any other reason.
    Reason(String),
}

impl Fail {
    /// The reason, as the answers give it.
    pub(super) fn reason(&self) -> &str {
        match self {
            Fail::Cycle { why, .. } | Fail::Reason(why) => why,
            Fail::Limit(why) => why,
        }
    }

    pub(super) fn into_reason(self) -> String {
        match self {
            Fail::Cycle { why, .. } | Fail::Reason(why) => why,
            Fail::Limit(why) => why.to_owned(),
        }
    }
}

/// A failure of the expression evaluator itself (a domain error, a bad
/// call), whose text is the reason. The evaluator writes each number of a
/// domain error in full (`1e308 * 1e308`); the reason writes it short.
impl From<EvalError> for Fail {
    fn from(err: EvalError) -> Self {
        Fail::Reason(match err {
            EvalError::Domain(msg) => short_numbers(&msg),
            err => err.to_string(),
        })
    }
}

impl fmt::Display for Fail {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(self.reason())
    }
}

/// What the computation of a value met: a cycle, or a limit of the budget.
/// A value is memoized only when it does not depend on where the
/// evaluation started: no limit was met, and it has a value or no cycle
/// was met ([`Taint::memoizable`]). A value read from a memo met nothing
/// in this computation.
#[derive(Debug, Clone, Copy, Default)]
pub(super) struct Taint {
    pub(super) cycle: bool,
    pub(super) limit: bool,
}

impl Taint {
    pub(super) const CYCLE: Taint = Taint {
        cycle: true,
        limit: false,
    };

    pub(super) const LIMIT: Taint = Taint {
        cycle: false,
        limit: true,
    };

    pub(super) fn merge(&mut self, other: Taint) {
        self.cycle |= other.cycle;
        self.limit |= other.limit;
    }

    /// Whether a value computed with this taint, with a value or not
    /// (`ok`), may be memoized.
    pub(super) fn memoizable(self, ok: bool) -> bool {
        !self.limit && (ok || !self.cycle)
    }
}
