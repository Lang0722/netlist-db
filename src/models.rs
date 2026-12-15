//! The model HSPICE uses for each MOSFET (its "model selector").
//!
//! A MOSFET names a model, e.g. `nch`. HSPICE looks at the levels of the
//! hierarchy, from the MOSFET's own up to the top level. At each level, if a
//! model of that name is defined, it is the one. Otherwise it is the first
//! bin of that name, in netlist order, whose ranges hold the transistor's
//! length and width; if none does, the search goes on one level up. The bins
//! of `nch` are the models `nch.1`, `nch.mc`, ... (`nch.` and any suffix):
//!
//! ``` text
//! LMIN <= L < LMAX   and   WMIN <= W < WMAX
//! ```
//!
//! Details, as measured on HSPICE P-2019.06 with `scripts/hspice_kit`:
//! - The levels are those of the instance path: a model (or a subckt) defined
//!   in the subckt of any instance above is seen, though the text of the
//!   MOSFET is not inside that subckt. One line can then use different models
//!   on different paths.
//! - A name with a dot cannot be named on an instance line, and a name with
//!   two dots (`n.ch.1`) is a bin of nothing.
//! - A bin must set its four limits: HSPICE stops if it looks at one that
//!   does not.
//! - HSPICE stops at an `X` line with no definition on its instance path, also
//!   if the same line resolves on another path. Here that is the error
//!   [`SelectError::NoSubckt`], and the walk goes on without the MOSFETs below
//!   the line. HSPICE runs a line that calls a Verilog-A module (`.hdl`) or a
//!   subckt in an encrypted block. This crate reads neither, so it reports
//!   those lines too.
//! - The model name is the first word after the fourth node of a MOSFET line that
//!   names a model on the instance path, else the fourth word if it names one.
//!   The words after it are values, in any number, and `OFF` takes a place among
//!   them and gives no value. More than 7 nodes before it make HSPICE stop
//!   ([`SelectError::TooManyNodes`]), and so does a fifth word that starts with a
//!   digit before it ([`SelectError::DigitFifthWord`]).
//! - A level's `.if` blocks are evaluated for each instance (see [`crate::eval`]).
//!   The statements of the active branch take their place in the level: a model
//!   or subckt in it serves the whole level, also a line above the block, and
//!   bins keep the order of the file. Other branches are not read. A condition
//!   that cannot be computed is an error ([`SelectError::Condition`]): HSPICE
//!   stops there.
//! - The limits are evaluated where the model is defined: those of a model
//!   of the top level with the top-level parameters (a subckt parameter of
//!   the same name does not change them), those of a model inside a subckt
//!   with the parameters of that subckt's instance (e.g.
//!   `LMIN='2.4e-7-(dxln+dlmisn)'` in a macro model).
//! - L and W are the instance's `L=` and `W=` or the first two values after
//!   its model name (else `.option DEFL`/`DEFW`, default 100u), times
//!   `.option SCALE`; the limits are multiplied by `.option SCALM`. HSPICE
//!   assigns the plain numbers of a line first and then its expressions, each in
//!   the order of the line, and the last one stays: `1u k w=5u` has W=k, and
//!   `1u 2u w=5u` has W=5u. So an expression wins over a number. The parentheses
//!   of a line only separate words, also after a key: `w=(2u + 3u)` is 2u, and
//!   `w=(2u+3u)` is 5u. A lone `+` takes a place and gives no value, as `OFF`
//!   does. The values after `ic=` belong to it. The width
//!   per finger (`W/NF`) is compared, unless `WNFLAG=0` on the instance line
//!   or, without one, `.option WNFLAG=0`. A `WNFLAG` in a model is ignored.
//! - A value at most 2e-15 (relative) below a limit counts as on it, so that
//!   `L='0.1u*3'` and `LMAX=3e-7` compare equal. (Measured: 1e-15 below does,
//!   3e-15 below does not, at limits from 1e-8 to 1e-4.)
//! - A FinFET bin (level 72) reads `nfin*` and `wsheet*`, not `wmin` and `wmax`.
//!   A line with no `nfin` reads 1. A bin with `wsheet*` needs a sheet width above
//!   0 on the line.
//!
//! Known gap. HSPICE evaluates the limits of each bin differently for one
//! MOSFET: the first one it makes (breadth first) that looks at the bin
//! evaluates them in its own instance, not where the model is defined (decks
//! `q_limits_*` of the kit, and the probe's case 7). This changes the choice
//! only if a level below the model binds a name that the limits read, in a way
//! that changes its value there (`parhier=local`, or a name no level above
//! binds), so for at most one MOSFET per bin, and for none if the limits are
//! numbers. It is not done here: a model is chosen for a transistor from its
//! own line and the levels above it, in any order of the walk.
//!
//! Other known limits (`golden/NOTES.md`, "Comparison rounds with HSPICE as the
//! reference", has the decks):
//! - HSPICE takes the fourth word as the model when another active line uses that
//!   word as a model. This crate looks at the definitions only.
//! - After the first use of a FinFET bin, HSPICE multiplies its `nfin` limits by
//!   `.option scalm`. So under `scalm` its choice can depend on the order of the
//!   lines. This crate uses the limits as written.
//! - HSPICE reads a parameter at most 31 levels above the reader, and a model at
//!   most 99 levels above. This crate has no such limits.
//! - Some `.if` conditions of one block give a branch in HSPICE that depends on
//!   the order of the instances. This crate gives the logical branch.
//!
//! The modules: `options` (the `.option` values), `bin_rules` (the rules of a
//! bin on numbers), `bins` (a bin's model card), `line` (a MOSFET line),
//! `index` (the models of a level), `select` (the choice for one MOSFET),
//! `path` (the instance path), `walk` (the list and the entry points),
//! `summary` (the counts) and `cycles` (the subckts a path can re-enter).

pub mod bin_rules;
mod bins;
mod cycles;
mod error;
mod index;
mod line;
pub mod options;
pub(crate) mod path;
mod select;
mod short;
mod summary;
pub(crate) mod walk;

pub use error::SelectError;
pub use select::Selection;
pub use short::Short;
pub use summary::ModelUsage;
pub use walk::MosfetModel;

#[cfg(test)]
mod tests;
