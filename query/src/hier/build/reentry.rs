//! The check for a definition instantiated inside an instance of itself
//! through nodes of different contexts (golden `hier_reentry`).
//!
//! A path between two nodes of one definition maps to a closed walk in the
//! definition graph (an edge `d -> e` for each edge of the nodes), so it
//! stays inside one strongly connected component of that graph. A
//! component whose definitions have one node each is a cycle of nodes,
//! which the search reported. So only the components with a definition of
//! several nodes are checked: for each of their nodes, in the order the
//! search finished them, the set of the component's definitions it
//! reaches, as a bit set. With no lookup scope, every definition has one
//! node, and nothing more is done.

use super::{Build, Csr, Edge, NONE};
use crate::model::DefId;

impl Build<'_> {
    /// Finds the nodes that reach another node of their definition: on an
    /// instance path through such a node, the definition is instantiated
    /// inside an instance of itself. Marks them `cyclic` and reports a
    /// cycle for each.
    pub(super) fn reentries(&mut self) {
        if self.too_large {
            return;
        }
        let mut def_nodes = vec![0_u32; self.net.defs.len()];
        for node in &self.nodes {
            def_nodes[node.def.idx()] += 1;
        }
        if def_nodes.iter().all(|&c| c <= 1) {
            return;
        }
        let graph = self.def_graph();
        let comp = components(&graph);
        let check = components_to_check(&graph, &comp, &def_nodes);
        drop((graph, def_nodes));
        let Some(sets) = self.reach_sets(&comp, &check) else {
            return;
        };
        let found: Vec<u32> = self
            .post
            .iter()
            .copied()
            .filter(|&n| sets.reenters(n as usize, self.nodes[n as usize].def))
            .collect();
        for n in found {
            self.state[n as usize].cyclic = true;
            if self.cycles.more {
                continue;
            }
            let steps = self.reentry_path(n as usize, &sets, &comp);
            if self.cycles.may_report(steps.len()) {
                self.cycles.report(steps, n);
            }
        }
    }

    /// The definition graph: by definition, the definitions that the edges
    /// of its nodes go to.
    fn def_graph(&self) -> Csr<u32> {
        let n_defs = self.net.defs.len();
        let mut counts = vec![0_u32; n_defs + 1];
        for node in &self.nodes {
            let calls = self.edges[node.edges.range()]
                .iter()
                .filter(|e| e.target != NONE)
                .count() as u32;
            counts[node.def.idx() + 1] += calls;
        }
        let mut graph = Csr::with_counts(counts, 0);
        for node in &self.nodes {
            for e in &self.edges[node.edges.range()] {
                if e.target != NONE {
                    graph.put(node.def.idx(), self.nodes[e.target as usize].def.0);
                }
            }
        }
        graph.done()
    }

    /// The reach sets of the nodes of the components to check (`check`, by
    /// component of `comp`); `None` when there are none, or when they do
    /// not fit in the budget (then the analysis stops).
    fn reach_sets(&mut self, comp: &[u32], check: &[bool]) -> Option<ReachSets> {
        let n_defs = self.net.defs.len();
        // the bit of each definition in its component, the words of a set
        let mut bit = vec![0_u32; n_defs];
        let mut bits_of = vec![0_u32; check.len()];
        for d in 0..n_defs {
            let c = comp[d] as usize;
            if check[c] {
                bit[d] = bits_of[c];
                bits_of[c] += 1;
            }
        }
        // the set of each node to check: `sets[slot[n]..slot[n] + words]`
        let mut slot = vec![NONE; self.nodes.len()];
        let mut total = 0_usize;
        for (n, node) in self.nodes.iter().enumerate() {
            let c = comp[node.def.idx()] as usize;
            if check[c] {
                slot[n] = total as u32;
                total += bits_of[c].div_ceil(64) as usize;
            }
        }
        if total == 0 {
            return None;
        }
        if self.used() + total > self.budget || total >= NONE as usize {
            self.too_large = true;
            return None;
        }
        let mut post_pos = vec![0_u32; self.nodes.len()];
        for (k, &n) in self.post.iter().enumerate() {
            post_pos[n as usize] = k as u32;
        }
        let mut sets = ReachSets {
            bit,
            bits_of,
            slot,
            sets: vec![0_u64; total],
            post_pos,
        };
        // in the order the search finished the nodes: a node after the
        // nodes its edges go to (but for the edges that close a cycle)
        for &n in &self.post {
            let n = n as usize;
            if sets.slot[n] == NONE {
                continue;
            }
            let c = comp[self.nodes[n].def.idx()];
            let (at, w) = (sets.slot[n] as usize, sets.words(c));
            for e in &self.edges[self.nodes[n].edges.range()] {
                let t = e.target as usize;
                if e.target == NONE || comp[self.nodes[t].def.idx()] != c {
                    continue;
                }
                let b = sets.bit[self.nodes[t].def.idx()];
                sets.sets[at + (b / 64) as usize] |= 1 << (b % 64);
                // a node the search finished later (a cycle of nodes) has
                // no set yet
                if t != n {
                    let from = sets.slot[t] as usize;
                    for k in 0..w {
                        let v = sets.sets[from + k];
                        sets.sets[at + k] |= v;
                    }
                }
            }
        }
        Some(sets)
    }

    /// A path from node `n` to another node of its definition: each step
    /// to a node the search finished earlier that reaches one.
    fn reentry_path(&self, n: usize, sets: &ReachSets, comp: &[u32]) -> Vec<(DefId, u32)> {
        let def = self.nodes[n].def;
        let b = sets.bit[def.idx()];
        let c = comp[def.idx()];
        let mut steps = Vec::new();
        let mut at = n;
        loop {
            let edges = &self.edges[self.nodes[at].edges.range()];
            let in_comp =
                |e: &&Edge| e.target != NONE && comp[self.nodes[e.target as usize].def.idx()] == c;
            if let Some(e) = edges
                .iter()
                .filter(in_comp)
                .find(|e| self.nodes[e.target as usize].def == def)
            {
                steps.push((self.nodes[at].def, e.elem));
                return steps;
            }
            let e = edges
                .iter()
                .filter(in_comp)
                .find(|e| {
                    let t = e.target as usize;
                    sets.post_pos[t] < sets.post_pos[at] && sets.has(t, b)
                })
                .expect("the set of a node comes from its edges");
            steps.push((self.nodes[at].def, e.elem));
            at = e.target as usize;
        }
    }
}

/// The definitions of its component that each node to check reaches.
struct ReachSets {
    /// By definition of a component to check: its bit in the sets of the
    /// component.
    bit: Vec<u32>,
    /// By component: the number of bits of its sets.
    bits_of: Vec<u32>,
    /// By node: the start of its set in `sets`; [`NONE`]: not checked.
    slot: Vec<u32>,
    sets: Vec<u64>,
    /// By node: its place in the order the search finished the nodes.
    post_pos: Vec<u32>,
}

impl ReachSets {
    /// The words of a set of component `c`.
    fn words(&self, c: u32) -> usize {
        self.bits_of[c as usize].div_ceil(64) as usize
    }

    /// The set of node `n` has bit `b`.
    fn has(&self, n: usize, b: u32) -> bool {
        (self.sets[self.slot[n] as usize + (b / 64) as usize] >> (b % 64)) & 1 == 1
    }

    /// Node `n`, of definition `def`, reaches another node of `def`.
    fn reenters(&self, n: usize, def: DefId) -> bool {
        self.slot[n] != NONE && self.has(n, self.bit[def.idx()])
    }
}

/// By component of `graph` (`comp`, the component of each definition): it
/// holds a definition of several nodes (`def_nodes`), and more than one
/// definition or a definition that calls itself.
fn components_to_check(graph: &Csr<u32>, comp: &[u32], def_nodes: &[u32]) -> Vec<bool> {
    let n_comps = comp.iter().map(|&c| c as usize + 1).max().unwrap_or(0);
    let mut size = vec![0_u32; n_comps];
    let mut multi = vec![false; n_comps];
    let mut self_call = vec![false; n_comps];
    for d in 0..graph.rows() {
        let c = comp[d] as usize;
        size[c] += 1;
        multi[c] |= def_nodes[d] > 1;
        self_call[c] |= graph.row(d).contains(&(d as u32));
    }
    (0..n_comps)
        .map(|c| multi[c] && (size[c] > 1 || self_call[c]))
        .collect()
}

/// The strongly connected components of `graph` (Tarjan, without
/// recursion). Returns the component of each vertex, numbered from 0.
fn components(graph: &Csr<u32>) -> Vec<u32> {
    let n = graph.rows();
    let mut index = vec![NONE; n];
    let mut low = vec![0_u32; n];
    let mut on_stack = vec![false; n];
    let mut comp = vec![NONE; n];
    let mut stack: Vec<u32> = Vec::new();
    // (vertex, its next edge)
    let mut calls: Vec<(u32, usize)> = Vec::new();
    let (mut next_index, mut n_comps) = (0_u32, 0_u32);
    for root in 0..n {
        if index[root] != NONE {
            continue;
        }
        index[root] = next_index;
        low[root] = next_index;
        next_index += 1;
        stack.push(root as u32);
        on_stack[root] = true;
        calls.push((root as u32, graph.range(root).start));
        while let Some(&(v, e)) = calls.last() {
            let v = v as usize;
            if e < graph.range(v).end {
                calls.last_mut().expect("not empty").1 = e + 1;
                let w = graph.items()[e] as usize;
                if index[w] == NONE {
                    index[w] = next_index;
                    low[w] = next_index;
                    next_index += 1;
                    stack.push(w as u32);
                    on_stack[w] = true;
                    calls.push((w as u32, graph.range(w).start));
                } else if on_stack[w] {
                    low[v] = low[v].min(index[w]);
                }
                continue;
            }
            calls.pop();
            if let Some(&(p, _)) = calls.last() {
                low[p as usize] = low[p as usize].min(low[v]);
            }
            if low[v] == index[v] {
                loop {
                    let w = stack.pop().expect("on the stack") as usize;
                    on_stack[w] = false;
                    comp[w] = n_comps;
                    if w == v {
                        break;
                    }
                }
                n_comps += 1;
            }
        }
    }
    comp
}
