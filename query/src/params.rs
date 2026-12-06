//! Parameter resolution: the value of a parameter as seen from an
//! instance path, under `.option parhier`, with the chain of the
//! definitions that gave it.
//!
//! The engine resolves the names of one path for one call:
//! - `resolver`: which definition of a name wins at each level, and the
//!   value of a name, a text or a function call (with `temper` and TNOM in
//!   its child `temperature`);
//! - `funcs` and `creation_order`: which function a call uses;
//! - `index`: lookups by name in long lists;
//! - `budget`: the bounds of one call and its work;
//! - `graph`: the nodes behind a value and the answer read from them;
//! - `fail`: why a value has none, and whether it may be memoized;
//! - `scope`: the scopes of a path and the kinds of text;
//! - `source_t0`: the value of a source function at t=0;
//! - `reasons` and `fmt`: the texts of the answers;
//! - `cond`: the truth of the `.if` conditions of the branches that hold
//!   `.connect` statements.
//!
//! Its clients are the queries [`Netlist::resolve_param`] (`param`),
//! [`Netlist::resolve_element`] (`element`) and [`Netlist::resolve_model`]
//! (`cards`, with the bin rules in `bins`), and `path_m`, the caveats of
//! an `m` expression of zero or less on the path, which all three add.
//! They add the caveats of the `.alter` blocks and sweeps of
//! `crate::other_runs`.
//!
//! Everything is computed on demand for one path, and memoized within one
//! call only.
//!
//! The model selector of `netlist-db` resolves parameters too, with its
//! own engine (`netlist_db::eval`): it gives values only, for every
//! instance as it expands the hierarchy, where this one gives a value with
//! the definitions and caveats behind it for one path. The scope rules
//! (`parhier`, the order of instance values, `.param` lines and `.subckt`
//! defaults, a text that reads its own name) are the same HSPICE rules in
//! both, and `query/tests/selector_agree.rs` checks that the two tools
//! agree on the size and bin of every MOSFET. Their expressions differ in
//! some forms that HSPICE was not asked about (the module doc of
//! `netlist_db::eval` lists where), and the selector evaluates `.if`
//! conditions where this engine reads every branch (it evaluates only the
//! conditions of `.connect` statements, module `cond`); so the two are kept
//! apart for now.

#[cfg(doc)]
use crate::Netlist;

mod bins;
mod budget;
mod cards;
mod cond;
mod creation_order;
mod element;
mod fail;
mod fmt;
mod funcs;
mod graph;
mod index;
mod param;
mod path_m;
mod reasons;
mod resolver;
mod scope;
mod source_t0;

#[cfg(test)]
mod tests;
