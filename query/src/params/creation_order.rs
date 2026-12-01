//! The instances of the hierarchy in the order HSPICE creates them, for
//! the creation-order rule of the function lookup (`crate::params::funcs`).
//!
//! HSPICE creates the instances breadth-first: level by level, in a level
//! by the order of the parents, in a parent by `X`-line order (golden
//! `hier_dotted_collision*`), so an instance comes first when it is less
//! deep, or as deep with a smaller list of `X`-line indices.

use super::budget::Budget;
use crate::{
    Netlist,
    model::{DefId, ElemIdx},
};
use std::cmp::Ordering;

/// An instance that a creation-order walk found.
#[derive(Debug)]
pub(super) struct First {
    /// Its instance path.
    pub(super) path: String,
    /// The `X` lines that make it and its ancestors, from the root (the
    /// definition that holds each, its index there).
    pub(super) lines: Vec<(DefId, ElemIdx)>,
}

impl First {
    /// The `X` line that makes the instance.
    pub(super) fn line(&self) -> (DefId, ElemIdx) {
        *self.lines.last().expect("an instance below the root")
    }
}

/// The number of walks in one call, and the walk that last reached each
/// node of the hierarchy graph (built at the first walk), so that a walk
/// visits each node once without clearing a set.
#[derive(Debug, Default)]
pub(super) struct Reached {
    walks: u32,
    by_node: Vec<u32>,
}

/// How far a walk goes.
#[derive(Debug, Clone, Copy)]
pub(super) enum Until<'a> {
    /// Up to the instance made by these `X`-line indices from the root:
    /// only the instances created before it.
    Before(&'a [u32]),
    /// To the end of the hierarchy.
    End,
}

/// What a walk found.
#[derive(Debug)]
pub(super) enum Outcome {
    /// No instance that evaluates the text.
    None,
    /// The first one.
    First(First),
    /// The walk read more `X` lines than the budget of the call allows.
    TooLarge,
}

/// One instance reached by the walk: its node of the hierarchy graph, the
/// step of its parent, the index of the `X` line that makes it, and its
/// `X`-line indices against those of the instance of [`Until::Before`].
#[derive(Debug, Clone, Copy)]
struct Step {
    node: u32,
    prev: u32,
    elem: u32,
    order: Ordering,
}

/// The step of the root.
const ROOT_STEP: u32 = 0;

/// A breadth-first walk of the hierarchy graph from the root, through the
/// nodes whose definitions `hides` does not take (the definitions of the
/// function), each node once (the first instance of a node comes before
/// the other ones, and so do the instances below it), up to `until`: the
/// first instance, made by `X` line `i` of `holder` with definition `d`,
/// for which `evaluates(holder, i, d)` holds (`None`: over the budget).
/// Each `X` line it reads counts against the budget of the call.
pub(super) fn first_instance(
    net: &Netlist,
    until: Until<'_>,
    hides: &dyn Fn(DefId) -> bool,
    evaluates: &mut dyn FnMut(DefId, ElemIdx, DefId) -> Option<bool>,
    budget: &Budget,
    reached: &mut Reached,
) -> Outcome {
    let hier = &net.hier;
    let mut steps: Vec<Step> = vec![Step {
        node: 0,
        prev: u32::MAX,
        elem: 0,
        order: Ordering::Equal,
    }];
    let mut level_steps: Vec<u32> = vec![ROOT_STEP];
    reached.walks += 1;
    let walk = reached.walks;
    if reached.by_node.len() != hier.nodes.len() {
        if budget.sticky_over(hier.nodes.len() / 64) {
            return Outcome::TooLarge;
        }
        reached.by_node = vec![0; hier.nodes.len()];
    }
    reached.by_node[0] = walk;
    let mut depth = 0;
    while !level_steps.is_empty()
        && match until {
            Until::Before(seq) => depth < seq.len(),
            Until::End => true,
        }
    {
        depth += 1;
        let last = matches!(until, Until::Before(seq) if depth == seq.len());
        let mut next = Vec::new();
        for &si in &level_steps {
            let step = steps[si as usize];
            let n = &hier.nodes[step.node as usize];
            for e in &hier.edges[n.edges.range()] {
                let order = match until {
                    Until::Before(seq) => step.order.then(e.elem.cmp(&seq[depth - 1])),
                    Until::End => Ordering::Equal,
                };
                // as deep as the instance of `until`: the instances from
                // here on come after it
                if last && order != Ordering::Less {
                    return Outcome::None;
                }
                if budget.sticky_over(1) {
                    return Outcome::TooLarge;
                }
                // `target` NONE: no visible definition
                let Some(t) = hier.nodes.get(e.target as usize) else {
                    continue;
                };
                if hides(t.def) {
                    continue;
                }
                match evaluates(n.def, e.elem as ElemIdx, t.def) {
                    None => return Outcome::TooLarge,
                    Some(true) => {
                        let line = (n.def, e.elem as ElemIdx);
                        return Outcome::First(path_of(net, &steps, si, line));
                    }
                    Some(false) => {}
                }
                if !last && reached.by_node[e.target as usize] != walk {
                    reached.by_node[e.target as usize] = walk;
                    next.push(u32::try_from(steps.len()).expect("fewer than 2^32 steps"));
                    steps.push(Step {
                        node: e.target,
                        prev: si,
                        elem: e.elem,
                        order,
                    });
                }
            }
        }
        level_steps = next;
    }
    Outcome::None
}

/// The instance made by `X` line `line` in the instance of step `at`.
fn path_of(net: &Netlist, steps: &[Step], mut at: u32, line: (DefId, ElemIdx)) -> First {
    let hier = &net.hier;
    let mut lines = vec![line];
    while at != ROOT_STEP {
        let step = steps[at as usize];
        let holder = hier.nodes[steps[step.prev as usize].node as usize].def;
        lines.push((holder, step.elem as ElemIdx));
        at = step.prev;
    }
    lines.reverse();
    let names: Vec<String> = lines
        .iter()
        .map(|&(holder, elem)| {
            let e = &net.defs[holder.idx()].elements[elem];
            net.syms.name(e.name).to_ascii_lowercase()
        })
        .collect();
    First {
        path: names.join("."),
        lines,
    }
}
