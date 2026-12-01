//! How many MOSFETs use each model, counted through the hierarchy without a
//! walk of each copy.
//!
//! The walk (`count`) goes down the instance hierarchy as the listing does,
//! but it looks up each subckt instance in a memo (`memo`) before it expands
//! it: an instance whose key was met before adds the counts kept for that key.
//! The memo is why a hierarchy of 300 million MOSFETs is counted in a fraction
//! of a second. It is sound if two instances with the same key have the same
//! counts. The counts of an instance of a definition `D`, made by a line `x`
//! at the end of an instance path, follow from:
//!
//! 1. `D` itself;
//! 2. the definitions that the lines in it and below it find for a model or
//!    subckt name: those on the instance path, with their active branches;
//! 3. the value of each expression that a line in it or below it evaluates (a
//!    size of a MOSFET, a value passed, a condition of an `.if` line, a limit of
//!    a bin it looks at);
//! 4. the subckts being expanded above it, and how deep it is: a line can find
//!    its own subckt, or be too deep (the errors `Recursive` and `TooDeep`).
//!
//! An error row counts by its text (see `Usage::error_numbers`); the path
//! shown with it is that of the first MOSFET met, which no count depends on.
//! The key holds each of the four:
//!
//! - (1) Both kinds of `MemoKey` hold the identity of `D`.
//! - (4) The instances of a definition that a path can re-enter
//!   ([`AST::reentrant_defs`]) are never kept. Below the others, no subckt on
//!   the path comes again. The depth: a key holds the level of the line when
//!   the level and the height seen for `D` so far reach past
//!   [`HSPICE_READ_REACH`](crate::eval::HSPICE_READ_REACH) (31 levels). A kept count was made by an expansion,
//!   which raised that height to the depth of its own subtree; so a key without
//!   a level finds only counts whose whole subtree, at the new level, stays
//!   within 31 levels of the top. There no line is near
//!   [`MAX_HIERARCHY_DEPTH`](crate::hierarchy::MAX_HIERARCHY_DEPTH) (256), and
//!   no read is past HSPICE's reach (each one is evaluated, so that
//!   `far_reads` is complete).
//! - (2) and (3), for `MemoKey::Reads`: `reads` finds, without evaluating,
//!   every name that the contents of `D` read at `D`'s level or above, through
//!   the instances below it (`Reads::all`), and those of them that come from
//!   above `D`'s level (`Reads::outside`). The key holds the list of the
//!   definitions seen (its number, see `Visible`), the value in the new
//!   instance of each value passed that is read, and the binding seen from the
//!   level of `x` of each name read from outside (`Scope::binding`: the value
//!   at the level that binds it). `D`'s own `.param` and defaults are texts of
//!   `D`, evaluated from these. So every expression below has the same value.
//!   When the reads cannot be known this way (a call of a function defined
//!   with `.param f(x)`, a bin of an instance above whose limits read
//!   parameters, a branch that defines models or subckts, a subckt that
//!   instantiates itself), the key is the other kind.
//! - (2) and (3), for `MemoKey::Context`: the key holds every value passed on
//!   `x` and the context of the level of `x`. Each instance that can change
//!   anything for the levels below it ([`memo::has_own_context`]) gets a new
//!   context; one that changes nothing keeps that of its level above. So two
//!   levels with the same context are under the same instance of the same
//!   level, and see the same definitions and the same parameters above `x`.
//!
//! The memo forgets the instances of a definition that seldom repeat, and
//! empties itself when it is too big: it then misses more, and counts the
//! same.

mod count;
mod memo;
mod reads;

use super::{error::SelectError, walk::log_far_reads};
use crate::{AST, ast::Model, eval::FarRead};
use count::Usage;

/// How many MOSFETs of a circuit use each model, counted through the
/// hierarchy: the summary of [`AST::mosfet_models`], for circuits too large
/// to list transistor by transistor (e.g. a 30 MB netlist whose hierarchy
/// holds 300 million MOSFETs). Each subckt instance that differs (by its
/// definition, and the parameters that its contents read) is evaluated
/// once; its counts are multiplied by the number of such instances.
#[derive(Debug, Clone, Default)]
pub struct ModelUsage<'a, 's> {
    /// the MOSFETs of the circuit. This count is too low if `errors` holds an
    /// error for an `X` line or a condition (not for one MOSFET) that hides
    /// MOSFETs, for example [`SelectError::NoSubckt`] for a line whose definition
    /// holds MOSFETs.
    pub mosfets: u64,
    /// each model chosen, and how many MOSFETs use it: the most used first
    pub models: Vec<(&'a Model<'s>, u64)>,
    /// each reason why no model could be chosen, how many MOSFETs it
    /// concerns (for [`SelectError::NoSubckt`], how many `X` lines), and the
    /// path of one of them: the most frequent first
    pub errors: Vec<(SelectError, u64, String)>,
    /// the reads where HSPICE can use a different value
    pub far_reads: Vec<FarRead>,
}

impl<'s> AST<'s> {
    /// How many MOSFETs of the circuit (the top level, and the subckt
    /// instances under it) use each model
    pub fn model_usage(&self) -> ModelUsage<'_, 's> {
        self.usage_from(None)
            .expect("the count of the top level has a start")
    }

    /// [`AST::model_usage`] for an instance of the subckt `name` (defined at
    /// the top level) with its default parameters. `None` if there is no
    /// such subckt.
    pub fn model_usage_of(&self, name: &str) -> Option<ModelUsage<'_, 's>> {
        self.usage_from(Some(name))
    }

    /// The counts from the top level, or from the subckt `subckt`
    fn usage_from(&self, subckt: Option<&str>) -> Option<ModelUsage<'_, 's>> {
        let (usage, far_reads) = self.with_start(subckt, |start| {
            let parhier = start.path[0].scope.parhier();
            let mut usage = Usage::new(self, start.top_branches, parhier, start.def);
            let ctx = usage.start_ctx(start.def, start.ast, start.active);
            let counts = usage.level(start.ast, start.active, start.path, ctx);
            usage.finish(&counts)
        })?;
        log_far_reads(&far_reads);
        Some(ModelUsage { far_reads, ..usage })
    }
}
