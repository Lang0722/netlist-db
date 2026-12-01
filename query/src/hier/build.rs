//! The search of the graph of (definition, context) nodes: the contexts,
//! the binds of the `X` lines, the order in which the search finishes the
//! nodes, and the call cycles. `finish` makes the answers and the
//! diagnostics from what it found ([`Searched`]).
//!
//! The walk of one instance path at query time (`crate::paths`, module
//! `ctx`) applies the same binding rule with machinery of its own, on
//! purpose: this search runs once over every (definition, context) node of
//! the deck, its context keeps each scope that nests a called name (with a
//! place map for a long context and binds cached by context), and its
//! lookups count toward the budget of the analysis; the walk cuts its
//! contexts to the scopes that change a lookup and counts toward a budget
//! of its own. Their work counts are pinned separately.

mod reentry;

use super::{
    BASE_BUDGET, Copies, Edge, MAX_CYCLE_STEPS, MAX_CYCLES, NONE, Node, SHORT_CTX,
    csr::{ByName, Csr},
};
use crate::{
    Netlist,
    intern::Sym,
    model::{DefId, ElemKind, ROOT, Range32, Root},
    names::{FxMap, FxSet},
};
use std::collections::HashSet;

/// What the analysis reads of each definition.
pub(super) struct DefTable {
    /// In the first run, and neither a duplicate nor inside one.
    pub(super) active: Vec<bool>,
    /// The first-run element lines that are not `X` lines (parasitics not
    /// counted), of every first-run definition (an inactive one too, for
    /// its row).
    pub(super) devices: Vec<u32>,
    /// The first-run `X` lines (element indices) of each active
    /// definition.
    pub(super) x_lines: Csr<u32>,
}

impl DefTable {
    /// The table of `net`, and the names that the first-run `X` lines of
    /// the active definitions call.
    fn new(net: &Netlist) -> (DefTable, FxSet<Sym>) {
        let n_defs = net.defs.len();
        // a definition comes after the one it is written inside
        let mut active = vec![false; n_defs];
        for (i, d) in net.defs.iter().enumerate() {
            active[i] =
                d.alter.is_none() && d.dup_of.is_none() && d.parent.is_none_or(|p| active[p.idx()]);
        }
        let mut x_lines = Csr::new(n_defs);
        let mut devices = vec![0_u32; n_defs];
        let mut called: FxSet<Sym> = FxSet::default();
        for (i, d) in net.defs.iter().enumerate() {
            if d.alter.is_none() {
                for (j, e) in d.elements.iter().enumerate() {
                    if e.alter.is_some() {
                        continue;
                    }
                    if e.kind != ElemKind::Instance {
                        devices[i] += u32::from(!e.parasitic);
                    } else if active[i] {
                        x_lines.push(j as u32);
                        called.extend(e.callee);
                    }
                }
            }
            x_lines.end_row();
        }
        let table = DefTable {
            active,
            devices,
            x_lines,
        };
        (table, called)
    }
}

/// The lookup scopes that the binds read, and the definitions whose binds
/// depend on them.
struct Scopes {
    /// The lookup scopes that nest each name that some `X` line calls.
    nested_in: ByName,
    /// By definition: an `X` line in it or below it (by name, over every
    /// definition a name can bind to) calls a name in `nested_in`. The
    /// others bind the same way in every context: their context is empty.
    hot: Vec<bool>,
}

impl Scopes {
    fn new(net: &Netlist, x_lines: &Csr<u32>, nested_in: ByName) -> Scopes {
        let hot = hot_defs(net, x_lines, &nested_in);
        Scopes { nested_in, hot }
    }
}

/// The lookup contexts: lists of definitions, each kept once.
struct Contexts {
    /// By context id; `list[0]` is empty.
    list: Vec<Vec<DefId>>,
    ids: FxMap<Vec<DefId>, u32>,
    /// The place of each definition in a context longer than
    /// [`SHORT_CTX`].
    places: FxMap<(u32, DefId), u32>,
    /// The entries of the contexts and of their place maps.
    cells: usize,
}

impl Contexts {
    fn new() -> Contexts {
        let mut ids = FxMap::default();
        ids.insert(Vec::new(), 0);
        Contexts {
            list: vec![Vec::new()],
            ids,
            places: FxMap::default(),
            cells: 0,
        }
    }

    /// The id of context `ctx`, added when new.
    fn id(&mut self, ctx: Vec<DefId>) -> u32 {
        if ctx.is_empty() {
            return 0;
        }
        if let Some(&id) = self.ids.get(&ctx) {
            return id;
        }
        let id = self.list.len() as u32;
        // a context is kept twice, a long one three times
        self.cells += 2 * ctx.len();
        if ctx.len() > SHORT_CTX {
            self.cells += ctx.len();
            for (k, &d) in ctx.iter().enumerate() {
                self.places.insert((id, d), k as u32);
            }
        }
        self.list.push(ctx.clone());
        self.ids.insert(ctx, id);
        id
    }

    fn get(&self, id: u32) -> &[DefId] {
        &self.list[id as usize]
    }
}

/// Where the search is with a node.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Visit {
    New,
    OnStack,
    Done,
}

/// The search state of one node.
#[derive(Debug, Clone, Copy)]
pub(super) struct NodeState {
    /// Its context.
    ctx: u32,
    /// Its place on the search stack (while it is on it).
    stack_pos: u32,
    visit: Visit,
    /// It is the first node of a cycle (the target of an edge that closes
    /// a cycle of nodes), or a node that reaches another node of its
    /// definition.
    pub(super) cyclic: bool,
}

/// The nodes of each definition.
struct DefNodes {
    /// By definition: its node with the empty context.
    plain: Vec<u32>,
    /// The nodes with another context.
    by_ctx: FxMap<(DefId, u32), u32>,
    /// By definition: its first and its last node.
    first: Vec<u32>,
    last: Vec<u32>,
}

/// One reported call cycle: the (definition, `X` line) steps, from a node
/// of the first definition to a node of the same definition.
pub(super) struct CycleReport {
    pub(super) steps: Vec<(DefId, u32)>,
    /// The first node: the cycle is on an instance path from the root when
    /// the root reaches it.
    pub(super) first: u32,
}

/// The reported call cycles, each once by its set of definitions.
#[derive(Default)]
pub(super) struct CycleLog {
    pub(super) cycles: Vec<CycleReport>,
    /// The definition sets of the reported cycles.
    sets: HashSet<Vec<DefId>>,
    /// More cycles than [`MAX_CYCLES`], or more steps than
    /// [`MAX_CYCLE_STEPS`].
    pub(super) more: bool,
    /// The steps read from the search stack so far.
    steps: usize,
}

impl CycleLog {
    /// Counts `steps` more steps read to report a cycle: false when no more
    /// cycle can be reported.
    fn may_report(&mut self, steps: usize) -> bool {
        self.steps += steps;
        if self.cycles.len() >= MAX_CYCLES || self.steps > MAX_CYCLE_STEPS {
            self.more = true;
            return false;
        }
        true
    }

    /// Reports the cycle `steps` from node `first`, unless a cycle through
    /// the same definitions is reported.
    fn report(&mut self, steps: Vec<(DefId, u32)>, first: u32) {
        let mut set: Vec<DefId> = steps.iter().map(|s| s.0).collect();
        set.sort_unstable();
        set.dedup();
        if self.sets.insert(set) {
            self.cycles.push(CycleReport { steps, first });
        }
    }
}

/// An `X` line of a node with no visible definition.
#[derive(Debug, Clone, Copy)]
pub(super) struct Unbound {
    pub(super) node: u32,
    /// The `X` line, in the elements of the node's definition.
    pub(super) elem: u32,
}

/// What the search found.
pub(super) struct Searched {
    pub(super) defs: DefTable,
    /// By definition: it nests a definition whose name some `X` line
    /// calls.
    pub(super) scoped: Vec<bool>,
    /// The lookup scopes of the last searches (see [`Scopes`]).
    pub(super) nested_in: ByName,
    pub(super) hot: Vec<bool>,
    pub(super) nodes: Vec<Node>,
    pub(super) state: Vec<NodeState>,
    /// By definition: its first node.
    pub(super) first_node: Vec<u32>,
    pub(super) edges: Vec<Edge>,
    /// The nodes `0..n_reached` are on instance paths from the root.
    pub(super) n_reached: u32,
    /// The nodes in the order the search finished them.
    pub(super) post: Vec<u32>,
    pub(super) cycles: CycleLog,
    pub(super) unbound: Vec<Unbound>,
    /// By definition: checked in its own context (see [`Build::alone`]).
    pub(super) alone: Vec<bool>,
    /// The lookups of the binds in long contexts.
    pub(super) bind_steps: usize,
    pub(super) budget: usize,
    pub(super) too_large: bool,
}

/// The state of one search.
struct Build<'n> {
    net: &'n Netlist,
    defs: DefTable,
    /// By definition: it nests a definition whose name some `X` line
    /// calls: it is a lookup scope.
    scoped: Vec<bool>,
    scopes: Scopes,
    /// The binding of (lookup chain, name), for the names in
    /// `scopes.nested_in`.
    bind_cache: FxMap<(u32, Sym), Option<DefId>>,
    contexts: Contexts,
    /// The lookups of the binds in contexts longer than [`SHORT_CTX`].
    bind_steps: usize,
    /// The nodes `0..n_reached` are on instance paths from the root.
    n_reached: u32,
    nodes: Vec<Node>,
    /// By node.
    state: Vec<NodeState>,
    def_nodes: DefNodes,
    edges: Vec<Edge>,
    /// The nodes in the order the search finished them.
    post: Vec<u32>,
    cycles: CycleLog,
    unbound: Vec<Unbound>,
    /// By definition: checked in its own context, as if instantiated at
    /// the top level (or inside its text parents), though no instance path
    /// from the root reaches it.
    alone: Vec<bool>,
    /// The most nodes, edges, context entries and bind lookups (see
    /// `bind_steps`) before the analysis stops.
    budget: usize,
    too_large: bool,
}

/// Searches the hierarchy of `net` with at most `budget` nodes, edges,
/// context entries and lookups in long contexts (default: 4 ×
/// (definitions + `X` lines) + [`BASE_BUDGET`]). Over the budget, the
/// search stops: only nested definitions used in very many combinations
/// along the instance paths get there. Returns what it found and the root node.
pub(super) fn search(net: &Netlist, budget: Option<usize>) -> (Searched, Option<u32>) {
    let n_defs = net.defs.len();
    let (defs, called) = DefTable::new(net);
    // a definition is a lookup scope when it nests a definition whose name
    // some `X` line calls: the other nested definitions change no lookup
    let nested_in = ByName::new(|| {
        net.def_index
            .keys()
            .filter(|&&(scope, name)| scope != ROOT && called.contains(&name))
            .map(|&(scope, name)| (name, scope))
    });
    let mut scoped = vec![false; n_defs];
    for &scope in nested_in.all() {
        scoped[scope.idx()] = true;
    }
    // the instance paths from the root have only the lookup scopes that
    // they can reach in their contexts: the search from the root uses
    // these (so a scope on no instance path makes no definition hot
    // there), and the imagined contexts use all
    let reach = reach_by_name(net, &defs);
    let (on_paths, all) = if nested_in.all().iter().all(|s| reach[s.idx()]) {
        (nested_in, None)
    } else {
        let on_paths = ByName::new(|| {
            nested_in
                .names()
                .flat_map(|name| nested_in.get(name).iter().map(move |&s| (name, s)))
                .filter(|&(_, s)| reach[s.idx()])
        });
        (on_paths, Some(nested_in))
    };
    drop(reach);
    let scopes = Scopes::new(net, &defs.x_lines, on_paths);
    let budget = budget.unwrap_or(4 * (n_defs + defs.x_lines.items().len()) + BASE_BUDGET);
    let mut b = Build::new(net, defs, scoped, scopes, budget);
    // the root (its nodes come first), then the definitions no path from
    // the root reaches (their `X` lines are checked, and their counts are
    // 0): first those whose name no `X` line calls, and the definitions
    // below them; then, in document order, those that no check reached
    let root_node = b.search_root();
    let imagined = all.map(|nested_in| Scopes::new(net, &b.defs.x_lines, nested_in));
    b.enter_imagined_phase(imagined);
    b.search_unreached(&called);
    drop(called);
    b.reentries();
    (b.into_searched(), root_node)
}

impl<'n> Build<'n> {
    fn new(
        net: &'n Netlist,
        defs: DefTable,
        scoped: Vec<bool>,
        scopes: Scopes,
        budget: usize,
    ) -> Build<'n> {
        let n_defs = net.defs.len();
        Build {
            net,
            defs,
            scoped,
            scopes,
            bind_cache: FxMap::default(),
            contexts: Contexts::new(),
            bind_steps: 0,
            n_reached: 0,
            nodes: Vec::new(),
            state: Vec::new(),
            def_nodes: DefNodes {
                plain: vec![NONE; n_defs],
                by_ctx: FxMap::default(),
                first: vec![NONE; n_defs],
                last: vec![NONE; n_defs],
            },
            edges: Vec::new(),
            post: Vec::new(),
            cycles: CycleLog::default(),
            unbound: Vec::new(),
            alone: vec![false; n_defs],
            budget,
            too_large: false,
        }
    }

    /// Searches from the root of the instance paths: its node, if any.
    fn search_root(&mut self) -> Option<u32> {
        let root_node = match self.net.root {
            Root::TopLevel => Some(self.node(ROOT, 0)),
            Root::Subckt(id) => {
                let ctx = self.text_ctx(id);
                Some(self.node(id, ctx))
            }
            Root::None => None,
        };
        if let Some(n) = root_node {
            self.search(n);
        }
        root_node
    }

    /// The nodes so far are the ones on instance paths from the root. The
    /// searches from here on are in imagined contexts, which read every
    /// lookup scope: `imagined`, when the root does not reach all of them.
    /// The cached binds stay valid: a bind reads the scopes of its chain
    /// only.
    fn enter_imagined_phase(&mut self, imagined: Option<Scopes>) {
        self.n_reached = self.nodes.len() as u32;
        if let Some(scopes) = imagined {
            self.scopes = scopes;
        }
    }

    /// Checks the definitions that no instance path from the root reaches
    /// (`called`: the names that some `X` line calls), each in its own
    /// context: with a nested `top`, the top level; then the active
    /// definitions with no node yet whose name no `X` line calls (and the
    /// definitions below them); then those that no check reached yet.
    fn search_unreached(&mut self, called: &FxSet<Sym>) {
        let net = self.net;
        if let Root::Subckt(_) = net.root
            && !self.defs.x_lines.row(ROOT.idx()).is_empty()
        {
            let n = self.node(ROOT, 0);
            self.alone[ROOT.idx()] = true;
            self.search(n);
        }
        for uncalled_only in [true, false] {
            for i in 1..net.defs.len() {
                if !self.defs.active[i]
                    || self.def_nodes.first[i] != NONE
                    || self.too_large
                    || (uncalled_only && called.contains(&net.defs[i].name))
                {
                    continue;
                }
                let id = DefId(i as u32);
                let ctx = self.text_ctx(id);
                let n = self.node(id, ctx);
                self.alone[i] = true;
                self.search(n);
            }
        }
    }

    fn into_searched(self) -> Searched {
        Searched {
            defs: self.defs,
            scoped: self.scoped,
            nested_in: self.scopes.nested_in,
            hot: self.scopes.hot,
            nodes: self.nodes,
            state: self.state,
            first_node: self.def_nodes.first,
            edges: self.edges,
            n_reached: self.n_reached,
            post: self.post,
            cycles: self.cycles,
            unbound: self.unbound,
            alone: self.alone,
            bind_steps: self.bind_steps,
            budget: self.budget,
            too_large: self.too_large,
        }
    }

    /// The context of definition `id` from the definitions it is written
    /// inside: as if it were instantiated inside an instance of its text
    /// parent, inside one of the parent's parent, ... (a top-level
    /// definition: the empty context).
    fn text_ctx(&mut self, id: DefId) -> u32 {
        let mut ctx = Vec::new();
        let mut at = self.net.defs[id.idx()].parent;
        while let Some(p) = at {
            if self.scoped[p.idx()] {
                ctx.push(p);
            }
            at = self.net.defs[p.idx()].parent;
        }
        self.contexts.id(ctx)
    }

    /// The node (`def`, `ctx`), added when new. A definition that is not
    /// hot binds the same way in every context: its context is empty.
    fn node(&mut self, def: DefId, ctx: u32) -> u32 {
        let ctx = if self.scopes.hot[def.idx()] { ctx } else { 0 };
        let index = &mut self.def_nodes;
        let found = if ctx == 0 {
            index.plain[def.idx()]
        } else {
            index.by_ctx.get(&(def, ctx)).copied().unwrap_or(NONE)
        };
        if found != NONE {
            return found;
        }
        let id = self.nodes.len() as u32;
        self.nodes.push(Node {
            def,
            edges: Range32 { start: 0, end: 0 },
            next: NONE,
            copies: Copies::Count(0),
        });
        self.state.push(NodeState {
            ctx,
            stack_pos: 0,
            visit: Visit::New,
            cyclic: false,
        });
        if ctx == 0 {
            index.plain[def.idx()] = id;
        } else {
            index.by_ctx.insert((def, ctx), id);
        }
        let last = index.last[def.idx()];
        if last == NONE {
            index.first[def.idx()] = id;
        } else {
            self.nodes[last as usize].next = id;
        }
        index.last[def.idx()] = id;
        id
    }

    /// The definition that an `X` line calling `callee` binds to with the
    /// lookup chain `chain` (a context id): the first nested definition of
    /// that name along the chain, else the top-level one. A name that no
    /// lookup scope nests needs one lookup; the others are cached by
    /// (chain, name). A long chain is read from its nearest scope, in turn
    /// with the place in the chain of each scope that nests the name, so a
    /// bind costs at most twice the shorter of the two reads; these lookups
    /// count toward the budget.
    fn bind(&mut self, callee: Sym, chain: u32) -> Option<DefId> {
        let net = self.net;
        let top = || net.def_index.get(&(ROOT, callee)).copied();
        if chain == 0 || !self.scopes.nested_in.contains(callee) {
            return top();
        }
        if let Some(&bound) = self.bind_cache.get(&(chain, callee)) {
            return bound;
        }
        let ctx = self.contexts.get(chain);
        let scopes = self.scopes.nested_in.get(callee);
        let nearest = if ctx.len() <= SHORT_CTX {
            ctx.iter()
                .find_map(|&s| net.def_index.get(&(s, callee)).copied())
        } else {
            // the context from its nearest scope, and the scopes of the
            // name with their places in the context, a step of each in
            // turn, until one of the two lists ends
            let mut best: Option<(u32, DefId)> = None;
            let mut found = None;
            for k in 0..ctx.len().max(scopes.len()) {
                if let Some(&s) = ctx.get(k) {
                    self.bind_steps += 1;
                    if let Some(&d) = net.def_index.get(&(s, callee)) {
                        found = Some(d);
                        break;
                    }
                } else {
                    break;
                }
                if let Some(&s) = scopes.get(k) {
                    self.bind_steps += 1;
                    if let Some(&at) = self.contexts.places.get(&(chain, s))
                        && best.is_none_or(|(p, _)| at < p)
                    {
                        best = Some((at, s));
                    }
                    if k + 1 == scopes.len() {
                        found = best.and_then(|(_, s)| net.def_index.get(&(s, callee)).copied());
                        break;
                    }
                }
            }
            found
        };
        let bound = nearest.or_else(top);
        self.bind_cache.insert((chain, callee), bound);
        bound
    }

    /// The nodes, edges, context entries and long bind lookups so far.
    fn used(&self) -> usize {
        self.nodes.len() + self.edges.len() + self.contexts.cells + self.bind_steps
    }

    /// Binds the `X` lines of node `n`: its edges.
    fn expand(&mut self, n: u32) {
        let def = self.nodes[n as usize].def;
        let ctx = self.state[n as usize].ctx;
        // the lookup chain of the `X` lines of `def`, which is also the
        // context of the instances they make: `def` (when it has nested
        // definitions), then the context of `n`, each definition once. A
        // definition that is not hot calls no nested name: the empty chain
        let chain_id = if self.scoped[def.idx()] && self.scopes.hot[def.idx()] {
            let outer = self.contexts.get(ctx);
            let mut chain = Vec::with_capacity(outer.len() + 1);
            chain.push(def);
            chain.extend(outer.iter().filter(|&&d| d != def));
            self.contexts.id(chain)
        } else {
            ctx
        };
        let start = self.edges.len();
        let net = self.net;
        let elements = &net.defs[def.idx()].elements;
        for k in self.defs.x_lines.range(def.idx()) {
            let j = self.defs.x_lines.items()[k];
            let target = elements[j as usize]
                .callee
                .and_then(|callee| self.bind(callee, chain_id))
                .map_or(NONE, |t| self.node(t, chain_id));
            if target == NONE {
                self.unbound.push(Unbound { node: n, elem: j });
            }
            self.edges.push(Edge { target, elem: j });
        }
        self.nodes[n as usize].edges = Range32 {
            start: start as u32,
            end: self.edges.len() as u32,
        };
        if self.used() > self.budget {
            self.too_large = true;
        }
    }

    /// A depth-first search from node `start` (no recursion: a hierarchy
    /// can be deep): binds the nodes it reaches, finds the cycles, and
    /// records the order in which it finishes the nodes.
    fn search(&mut self, start: u32) {
        if self.state[start as usize].visit != Visit::New || self.too_large {
            return;
        }
        // (node, its next edge)
        let mut stack: Vec<(u32, u32)> = Vec::new();
        self.enter(start, &mut stack);
        while let Some(&(n, at)) = stack.last() {
            if self.too_large {
                return;
            }
            if at < self.nodes[n as usize].edges.end {
                stack.last_mut().expect("not empty").1 = at + 1;
                let t = self.edges[at as usize].target;
                if t == NONE {
                    continue;
                }
                match self.state[t as usize].visit {
                    Visit::New => self.enter(t, &mut stack),
                    Visit::OnStack => self.back_edge(t, &stack),
                    Visit::Done => {}
                }
            } else {
                self.state[n as usize].visit = Visit::Done;
                self.post.push(n);
                stack.pop();
            }
        }
    }

    fn enter(&mut self, n: u32, stack: &mut Vec<(u32, u32)>) {
        self.expand(n);
        let state = &mut self.state[n as usize];
        state.visit = Visit::OnStack;
        state.stack_pos = stack.len() as u32;
        stack.push((n, self.nodes[n as usize].edges.start));
    }

    /// The edge just taken from the top of `stack` goes to node `t`, which
    /// is on the stack: a cycle.
    fn back_edge(&mut self, t: u32, stack: &[(u32, u32)]) {
        self.state[t as usize].cyclic = true;
        let segment = &stack[self.state[t as usize].stack_pos as usize..];
        if !self.cycles.may_report(segment.len()) {
            return;
        }
        let steps: Vec<(DefId, u32)> = segment
            .iter()
            .map(|&(n, at)| (self.nodes[n as usize].def, self.edges[at as usize - 1].elem))
            .collect();
        self.cycles.report(steps, t);
    }
}

/// By definition: an instance path from the root can reach it (by name,
/// over every definition a name can bind to, so a superset), or it is a
/// definition that a nested `top` is written inside (its context holds
/// them). The cost is linear in the definitions and `X` lines.
fn reach_by_name(net: &Netlist, defs: &DefTable) -> Vec<bool> {
    let n_defs = net.defs.len();
    let mut reach = vec![false; n_defs];
    let start = match net.root {
        Root::TopLevel => ROOT,
        Root::Subckt(id) => id,
        Root::None => return reach,
    };
    let mut at = net.defs[start.idx()].parent;
    while let Some(p) = at {
        reach[p.idx()] = true;
        at = net.defs[p.idx()].parent;
    }
    let by_name = ByName::new(|| {
        (1..n_defs)
            .filter(|&i| defs.active[i])
            .map(|i| (net.defs[i].name, DefId(i as u32)))
    });
    reach[start.idx()] = true;
    let mut work = vec![start.idx()];
    let mut done: FxSet<Sym> = FxSet::default();
    while let Some(d) = work.pop() {
        let elements = &net.defs[d].elements;
        for &j in defs.x_lines.row(d) {
            let Some(c) = elements[j as usize].callee else {
                continue;
            };
            if !done.insert(c) {
                continue;
            }
            for &t in by_name.get(c) {
                if !reach[t.idx()] {
                    reach[t.idx()] = true;
                    work.push(t.idx());
                }
            }
        }
    }
    reach
}

/// By definition: an `X` line in it, or in a definition that one of its
/// `X` lines can bind to, and so on down, calls a name in `nested_in`. A
/// name can bind to every definition of that name (top-level or nested
/// anywhere), so this is a superset. An `X` line below a definition that
/// is not hot binds to a top-level definition in every context. The cost
/// is linear in the definitions and `X` lines.
fn hot_defs(net: &Netlist, x_lines: &Csr<u32>, nested_in: &ByName) -> Vec<bool> {
    let n_defs = net.defs.len();
    let mut hot = vec![false; n_defs];
    if nested_in.is_empty() {
        return hot;
    }
    let callees = |d: usize| {
        let elements = &net.defs[d].elements;
        x_lines
            .row(d)
            .iter()
            .filter_map(move |&j| elements[j as usize].callee)
    };
    // the definitions that call each name
    let callers = ByName::new(|| {
        (0..n_defs).flat_map(move |d| callees(d).map(move |c| (c, DefId(d as u32))))
    });
    let mut work: Vec<usize> = (0..n_defs)
        .filter(|&d| callees(d).any(|c| nested_in.contains(c)))
        .collect();
    for &d in &work {
        hot[d] = true;
    }
    let mut done: FxSet<Sym> = FxSet::default();
    while let Some(d) = work.pop() {
        let name = net.defs[d].name;
        if d == ROOT.idx() || !done.insert(name) {
            continue;
        }
        for &c in callers.get(name) {
            if !hot[c.idx()] {
                hot[c.idx()] = true;
                work.push(c.idx());
            }
        }
    }
    hot
}
