//! Parameter resolution: the value of a parameter as seen from an
//! instance path, under `.option parhier`, with the chain of the
//! definitions that gave it.
//!
//! The engine resolves the names of one path for one call:
//! - `resolver`: which definition of a name wins at each level, and the
//!   value of a name, a text or a function call;
//! - `funcs` and `creation_order`: which function a call uses;
//! - `index`: lookups by name in long lists;
//! - `budget`: the bounds of one call and its work;
//! - `graph`: the nodes behind a value and the answer read from them;
//! - `fail`: why a value has none, and whether it may be memoized;
//! - `scope`: the scopes of a path and the kinds of text;
//! - `source_t0`: the value of a source function at t=0;
//! - `reasons` and `fmt`: the texts of the answers.
//!
//! Its clients are the queries [`Netlist::resolve_param`] (`param`),
//! [`Netlist::resolve_element`] (`element`) and [`Netlist::resolve_model`]
//! (`cards`, with the bin rules in `bins`). `other_runs` holds the caveats
//! of the `.alter` blocks and sweeps, which `crate::hier` and
//! `crate::paths` use too.
//!
//! Everything is computed on demand for one path, and memoized within one
//! call only.

#[cfg(doc)]
use crate::Netlist;

mod bins;
mod budget;
mod cards;
mod creation_order;
mod element;
mod fail;
mod fmt;
mod funcs;
mod graph;
mod index;
mod other_runs;
mod param;
mod reasons;
mod resolver;
mod scope;
mod source_t0;

pub(crate) use fmt::{loc_str, param_text};
pub(crate) use funcs::{STATISTICAL, statistical};

#[cfg(test)]
mod tests;
