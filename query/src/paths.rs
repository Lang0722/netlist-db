//! Instance paths (`x1.x2.m3`), found as HSPICE names the instances.
//!
//! An instance name can hold a `.` (`X0.AAA`), so a path is not split at
//! every `.`, and two instances can get one full name. HSPICE creates the
//! instances breadth-first: level by level, in a level by the order of the
//! parent instances, and in a parent by `X`-line order. The instance it
//! creates first gets the full name; HSPICE lists a later one as circuit
//! `.` (golden `hier_dotted_collision`, `hier_dotted_collision_deep`,
//! `hier_dotted_collision_order`, `hier_dotted_collision_order_rev`,
//! `hier_dotted_collision_xline_order`). The instances below the later one
//! still get full names from that name (`hier_dotted_collision_below`).
//! HSPICE finds an element by splitting its path at the last `.`: the first
//! instance created with the full name before it, then the element of that
//! name in it (golden `elem_dotted_name_collision`,
//! `elem_dotted_name_collision_rev`). So a device that only a later
//! instance with that full name holds is not found
//! (`hier_dotted_collision_hidden`). [`walk()`] searches the instances whose
//! full names are prefixes of the path in creation order. Each `X` line on
//! the path binds to its definition along the path (see [`crate::hier`]).
//! A path that names nothing is read again through the levels that an
//! included DSPF flattens (`xtop.xb0.xi0.mn1` as `xtop.mxb0/xi0/mn1`;
//! module `flattened`, which says the order of the readings).
//!
//! The modules: `walk` (what a walk gives), `search` (the literal walk and
//! its search), `flattened` ([`walk()`]: the literal walk, then the names
//! that a DSPF flattens), `ctx` (the lookup contexts and the binding of an
//! `X` line), `elem_names` (the elements of a definition by name), `scope`
//! (the scope that a path names, [`instance_scope`]), `caveats` (the
//! caveats of a walked path, [`crate::Netlist::path_caveats`]), `capped` (a
//! caveat that counts the others of its kind) and `below` (paths below a
//! scope written with another divider, [`PathsBelow`]).

mod below;
mod capped;
mod caveats;
mod ctx;
mod elem_names;
mod flattened;
mod scope;
mod search;
mod walk;

pub(crate) use below::{BelowElement, BelowMiss, MissKind, PathsBelow};
pub(crate) use capped::Capped;
pub(crate) use ctx::BindScope;
pub(crate) use elem_names::ElemNames;
pub(crate) use flattened::walk;
pub(crate) use scope::{InstanceScope, ScopeUse, instance_scope};
pub(crate) use walk::{Walk, Want};

#[cfg(test)]
mod tests {
    use super::{Want, walk};
    use crate::{
        LoadOptions, Netlist, QueryError,
        model::{DefId, ElemIdx, ROOT},
    };
    use std::path::Path;

    /// The elements of instance path `path`: for each, the definition that
    /// holds it and its index there. `""` or `"."` is the root (no elements).
    fn split_path(net: &Netlist, path: &str) -> Result<Vec<(DefId, ElemIdx)>, QueryError> {
        walk(net, path, Want::Element).map(|w| w.elements().collect())
    }

    #[test]
    fn split_path_levels() {
        let deck = Path::new(env!("CARGO_MANIFEST_DIR")).join("../golden/cases/nested_def/deck.sp");
        let net = Netlist::load(&LoadOptions::new(deck)).unwrap();
        let def = |name: &str| match net.find_def(name) {
            crate::DefLookup::Found(id) => id,
            other => panic!("{other:?}"),
        };
        assert!(split_path(&net, "").unwrap().is_empty());
        assert!(split_path(&net, " . ").unwrap().is_empty());
        let got = split_path(&net, "X1.xd.XC.rc").unwrap();
        let defs: Vec<DefId> = got.iter().map(|&(d, _)| d).collect();
        assert_eq!(
            defs,
            [ROOT, def("outer"), def("outer>deep"), def("outer>cell")]
        );
        let (d, i) = got[3];
        assert_eq!(net.syms.name(net.defs[d.idx()].elements[i].name), "rc");
        assert!(matches!(
            split_path(&net, "x1.nosuch"),
            Err(QueryError::NotFound { .. })
        ));
        assert!(matches!(
            split_path(&net, "x1."),
            Err(QueryError::BadArgument(_))
        ));
    }
}
