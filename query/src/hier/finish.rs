//! From what the search found to the answers of the analysis: the copies
//! of the nodes and of the definitions, the `x_lines`, the diagnostics,
//! and the expanded totals.

use super::{
    Copies, DefHier, Hier, LoadFacts, NONE,
    build::Searched,
    checks::{self, Rejections},
    expanded,
};
use crate::{
    Netlist,
    api::Level,
    model::{DefId, Diag, Root},
};

/// The hierarchy and its diagnostics from `s`, what the search of `net`
/// found from the node `root_node` (with the facts `facts` of the load).
/// The diagnostics come in this order: call cycles, `X` lines with no
/// visible definition, port counts, `m` <= 0, duplicate element names, the
/// forms that HSPICE rejects ([`crate::rejects`]), and a stopped analysis.
pub(super) fn finish(
    net: &Netlist,
    mut s: Searched,
    root_node: Option<u32>,
    facts: LoadFacts,
) -> (Hier, Vec<Diag>) {
    let infinite = propagate_copies(net, &mut s, root_node);
    let mut hier = Hier {
        too_large: s.too_large,
        n_reached: s.n_reached,
        bind_steps: s.bind_steps,
        defs: def_facts(&s),
        nodes: std::mem::take(&mut s.nodes),
        edges: std::mem::take(&mut s.edges),
        ..Hier::default()
    };
    // a stopped analysis left nodes without edges
    if !s.too_large {
        count_x_lines(&mut hier);
    }
    let mut diags = Vec::new();
    let rejections = checks::check(net, &mut hier, &mut s, &facts, infinite, &mut diags);
    if s.too_large {
        diags.push(Diag {
            level: Level::Warning,
            code: "hierarchy_too_large",
            message: format!(
                "the nested definitions are used in too many combinations along the instance paths (the analysis needs more than {} context entries, nodes, edges, lookups in long contexts and cycle-check entries): the hierarchy was not analysed, so copies, expanded totals, `x_lines` and `X` line bindings are not given (`null`)",
                s.budget
            ),
            loc: None,
        });
    }
    set_expanded(net, &mut hier, &rejections, &facts.dspf_defs);
    (hier, diags)
}

/// Sets the copies of each node of `s`: 1 for the root node, and for each
/// other node the sum of the copies of the nodes that call it, once per
/// `X` line. Returns whether a call cycle that a path from the root reaches
/// makes a node infinite.
fn propagate_copies(net: &Netlist, s: &mut Searched, root_node: Option<u32>) -> bool {
    let n_nodes = s.nodes.len();
    let mut count: Vec<Option<u64>> = vec![Some(0); n_nodes];
    let mut infinite = vec![false; n_nodes];
    if let Some(r) = root_node {
        count[r as usize] = Some(1);
    }
    if !s.too_large {
        // in an order where each node comes after the nodes that call it
        // (but for the edges that close a cycle)
        for &n in s.post.iter().rev() {
            let n = n as usize;
            // a cycle that no path from the root reaches makes nothing
            if s.state[n].cyclic && count[n] != Some(0) {
                infinite[n] = true;
            }
            let (c, inf) = (count[n], infinite[n]);
            for e in &s.edges[s.nodes[n].edges.range()] {
                if e.target != NONE {
                    let t = e.target as usize;
                    count[t] = match (count[t], c) {
                        (Some(a), Some(b)) => a.checked_add(b),
                        _ => None,
                    };
                    infinite[t] |= inf;
                }
            }
        }
    }
    for (n, node) in s.nodes.iter_mut().enumerate() {
        node.copies = if s.too_large {
            Copies::TooLarge
        } else if net.root == Root::None {
            Copies::NoRoot
        } else if infinite[n] {
            Copies::Cycle
        } else {
            count[n].map_or(Copies::Overflow, Copies::Count)
        };
    }
    infinite.contains(&true)
}

/// The facts of each definition: its first node, devices and lookup-scope
/// flags, and the sum of the copies of its nodes (an inactive definition
/// has no node).
fn def_facts(s: &Searched) -> Vec<DefHier> {
    (0..s.first_node.len())
        .map(|i| {
            let mut at = s.first_node[i];
            let mut copies = None;
            while at != NONE {
                let node = &s.nodes[at as usize];
                copies = Some(copies.map_or(node.copies, |c: Copies| c.add(node.copies)));
                at = node.next;
            }
            DefHier {
                first_node: s.first_node[i],
                x_lines: 0,
                devices: s.defs.devices[i],
                copies: match copies {
                    Some(c) => c,
                    None if !s.defs.active[i] => Copies::Inactive,
                    None => Copies::TooLarge,
                },
                scoped: s.scoped[i],
                hot: s.hot[i],
            }
        })
        .collect()
}

/// Sets the `x_lines` of each definition: each `X` line once for each
/// definition it binds to in the binding nodes of its definition (the
/// edges of the nodes of a definition align).
fn count_x_lines(hier: &mut Hier) {
    let mut x_lines = vec![0_u32; hier.defs.len()];
    let mut targets: Vec<DefId> = Vec::new();
    for i in 0..hier.defs.len() {
        let id = DefId(i as u32);
        let Some((_, first)) = hier.def_nodes(id).next() else {
            continue;
        };
        for j in 0..first.edges.range().len() {
            targets.clear();
            for (_, node) in hier.binding_nodes(id) {
                let e = hier.edges[node.edges.start as usize + j];
                if e.target != NONE {
                    targets.push(hier.nodes[e.target as usize].def);
                }
            }
            targets.sort_unstable();
            targets.dedup();
            for t in &targets {
                x_lines[t.idx()] += 1;
            }
        }
    }
    for (d, n) in hier.defs.iter_mut().zip(x_lines) {
        d.x_lines = n;
    }
}

/// Sets the expanded totals of `hier`, with their note: why they are not
/// given, or the caveats of `rejections`. `dspf_defs`: by definition, an
/// included DSPF gives it parasitics.
fn set_expanded(net: &Netlist, hier: &mut Hier, rejections: &Rejections, dspf_defs: &[bool]) {
    let why_none = if hier.too_large {
        Some("too many lookup contexts (diagnostic `hierarchy_too_large`)")
    } else if net.root == Root::None {
        Some("no top-level instances")
    } else if hier.defs.iter().any(|d| d.copies == Copies::Cycle) {
        Some(
            "a call cycle: a definition is instantiated inside an instance of itself, and HSPICE rejects the deck (diagnostic `subckt_cycle`)",
        )
    } else if hier.defs.iter().any(|d| d.copies == Copies::Overflow) {
        Some("overflow: more than 2^64 instances")
    } else {
        None
    };
    let totals = match why_none {
        Some(why) => Err(why),
        None => expanded::totals(net, hier, dspf_defs).ok_or("overflow: more than 2^64 devices"),
    };
    match totals {
        Err(why) => hier.expanded_note = Some(why.to_owned()),
        Ok(t) => {
            hier.expanded_devices = Some(t.devices);
            hier.expanded_instances = Some(t.instances);
            hier.expanded_parasitics = (!t.parasitics.is_empty()).then_some(t.parasitics);
            hier.expanded_note = rejections.note();
        }
    }
}
