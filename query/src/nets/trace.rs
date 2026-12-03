//! [`Netlist::trace_net`]: where a net goes through ports, breadth-first
//! from its scope, down into the instances that its `X` lines make and up
//! along the chain of the start scope.

use super::{ChainLevel, NetScope};
use crate::{
    Netlist,
    api::{Hop, MAX_LIMIT, NetTrace, NetView, Page, QueryError, TraceDir, page},
    intern::Sym,
    model::{DefId, ElemKind, ElemRef},
    paths::{Capped, Want, walk},
};
use std::collections::{HashSet, VecDeque};
use std::ops::ControlFlow;

/// The most steps of one trace: a trace that would find more stops there.
const MAX_HOPS: usize = 100_000;

/// A net to go on from: the scope, the net key, the number of steps to it.
struct Step {
    at: NetScope,
    key: u32,
    depth: u32,
}

/// A step found from a [`Step`]: the hop, the scope it reaches and the net
/// key there.
struct Next {
    hop: Hop,
    to: NetScope,
    key: u32,
}

/// The caveats of the places where a trace stops, one of each kind.
struct TraceNotes {
    /// An `X` line with no visible definition.
    unbound: Capped,
    /// An `X` line whose node count is not the port count.
    mismatch: Capped,
    /// Ground or a `.global` name reached.
    stopped: Capped,
    /// A step whose instance path names another instance.
    renamed: Capped,
    /// A net that `.connect` statements join.
    joined: Capped,
    /// A `.connect` statement of such a net in an `.if` branch.
    joined_if: Capped,
    /// A `.connect` statement of an `.alter` block on a net reached.
    joined_alter: Capped,
}

/// The elements of types that the parser does not read, and the element
/// lines that a load error skipped, on the nets of a trace.
#[derive(Default)]
struct TraceIncomplete {
    /// Their full names, at most [`MAX_LIMIT`].
    names: Vec<String>,
    /// All of them.
    total: usize,
}

/// What a [`Trace`] found.
struct Finished {
    hops: Vec<Hop>,
    /// It stopped at [`MAX_HOPS`] steps or at its depth cap.
    truncated: bool,
    incomplete: TraceIncomplete,
    caveats: Vec<String>,
}

/// One breadth-first trace.
struct Trace<'n> {
    net: &'n Netlist,
    down: bool,
    up: bool,
    /// The most steps from the start.
    depth: u32,
    /// A path with no call cycle holds each definition at most once, so it
    /// goes at most this far up and then down. Only a call cycle (which
    /// HSPICE rejects, diagnostic `subckt_cycle`) goes further, with a
    /// longer path at each step: the cap bounds the memory.
    cap: u32,
    /// The chain of the start scope: the trace goes up along it.
    chain: &'n [ChainLevel],
    /// Each (instance path, definition, net key) once.
    seen: HashSet<(String, DefId, u32)>,
    queue: VecDeque<Step>,
    hops: Vec<Hop>,
    notes: TraceNotes,
    incomplete: TraceIncomplete,
    /// The trace stopped at [`MAX_HOPS`] steps.
    full: bool,
    /// The trace stopped at `cap` steps from the start.
    cut: bool,
}

impl Netlist {
    /// Where net `net` of the instance `scope_path` goes through ports, up
    /// to `depth` steps: `Down` into the instances whose `X` lines have a
    /// pin on it (to the port of that pin), `Up` from a port of the scope to
    /// the net of the parent on that pin, `Both` from every net reached.
    /// Breadth-first, nearest first; each (instance, net) once. Ground and
    /// the `.global` names connect at every level by name, so the trace
    /// does not follow them. At most `MAX_HOPS` steps: more gives
    /// `truncated`.
    pub fn trace_net(
        &self,
        scope_path: &str,
        net: &str,
        dir: TraceDir,
        depth: u32,
        page_req: &Page,
    ) -> Result<NetTrace, QueryError> {
        // the start net must exist in the scope; it can be a full node name
        let start = self.full_name(
            scope_path,
            net,
            NetView::Logical,
            &Page {
                limit: 0,
                cursor: None,
            },
        )?;
        let (info, key, chain) = (start.answer.info, start.answer.key, start.answer.chain);
        let from = chain.end().clone();
        let mut caveats = start.notes;
        caveats.extend(chain.caveats);
        let mut trace = Trace::new(self, &chain.levels, dir, depth);
        trace.record_incomplete(&from, key);
        trace.note_joined(&from, key, &info.net);
        let nets = self.def_nets(from.scope.def);
        if nets.is_ground(key) || nets.is_global(key) {
            caveats.push(format!(
                "`{}` is {}: it is one net at every level by its name, so the trace does not follow it through ports",
                info.net,
                if nets.is_ground(key) { "ground" } else { "a `.global` net" }
            ));
        } else {
            trace.run(from, key);
        }
        let done = trace.finish();
        caveats.extend(done.caveats);
        Ok(NetTrace {
            scope: info.scope,
            net: info.net,
            hops: page(done.hops.into_iter(), page_req)?,
            truncated: done.truncated,
            connectivity_incomplete: done.incomplete.total > 0,
            incomplete_due_to: done.incomplete.names,
            caveats,
        })
    }
}

impl<'n> Trace<'n> {
    fn new(net: &'n Netlist, chain: &'n [ChainLevel], dir: TraceDir, depth: u32) -> Self {
        let (down, up) = match dir {
            TraceDir::Down => (true, false),
            TraceDir::Up => (false, true),
            TraceDir::Both => (true, true),
        };
        Trace {
            net,
            down,
            up,
            depth,
            cap: u32::try_from(2 * net.defs.len() + 2).unwrap_or(u32::MAX),
            chain,
            seen: HashSet::new(),
            queue: VecDeque::new(),
            hops: Vec::new(),
            notes: TraceNotes {
                unbound: Capped::new("`X` line"),
                mismatch: Capped::new("`X` line"),
                stopped: Capped::new("net"),
                renamed: Capped::new("step"),
                joined: Capped::new("net"),
                joined_if: Capped::new("net"),
                joined_alter: Capped::new("net"),
            },
            incomplete: TraceIncomplete::default(),
            full: false,
            cut: false,
        }
    }

    /// Traces from net `key` of `start`, nearest first, until the queue is
    /// empty or the trace has [`MAX_HOPS`] steps.
    fn run(&mut self, start: NetScope, key: u32) {
        self.seen.insert((start.path.clone(), start.scope.def, key));
        self.queue.push_back(Step {
            at: start,
            key,
            depth: 0,
        });
        while let Some(step) = self.queue.pop_front() {
            if step.depth >= self.depth {
                continue;
            }
            if step.depth >= self.cap {
                self.cut = true;
                continue;
            }
            let mut next = Vec::new();
            if self.down {
                self.down_hops(&step, &mut next);
            }
            if self.up {
                self.up_hops(&step, &mut next);
            }
            for n in next {
                if self.push(n, step.depth + 1).is_break() {
                    self.full = true;
                    return;
                }
            }
        }
    }

    /// A hop of `step` at `depth`: each (instance, net) once, at most
    /// [`MAX_HOPS`] (`Break`: the trace is full). The trace goes on from
    /// the net reached, unless it is ground or a `.global` name.
    fn push(&mut self, n: Next, depth: u32) -> ControlFlow<()> {
        let Next { mut hop, to, key } = n;
        if !self.seen.insert((to.path.clone(), to.scope.def, key)) {
            return ControlFlow::Continue(());
        }
        if self.hops.len() >= MAX_HOPS {
            return ControlFlow::Break(());
        }
        hop.connectivity_incomplete = self.record_incomplete(&to, key);
        self.note_joined(&to, key, &hop.to_net);
        let nets = self.net.def_nets(to.scope.def);
        if nets.is_ground(key) || nets.is_global(key) {
            self.notes.stopped.add(|| {
                format!(
                    "`{}` in `{}` is {}: one net at every level by its name, so the trace does not follow it further",
                    hop.to_net,
                    hop.to_scope,
                    if nets.is_ground(key) { "ground" } else { "a `.global` net" }
                )
            });
        } else {
            self.queue.push_back(Step { at: to, key, depth });
        }
        self.hops.push(hop);
        ControlFlow::Continue(())
    }

    /// The steps down from net `step.key`: into the instance that each `X`
    /// line with a pin on it makes, to the port of that pin.
    fn down_hops(&mut self, step: &Step, next: &mut Vec<Next>) {
        let net = self.net;
        let node = &step.at;
        let from_net = net.syms.name(Sym(step.key));
        let d = &net.defs[node.scope.def.idx()];
        let nets = net.def_nets(node.scope.def);
        for &(i, k) in net.logical_pins(&nets, step.key).iter() {
            let e = &d.elements[i as usize];
            if e.kind != ElemKind::Instance {
                continue;
            }
            let x = net.syms.name(e.name).to_ascii_lowercase();
            let child_path = if node.path.is_empty() {
                x.clone()
            } else {
                format!("{}.{x}", node.path)
            };
            let Some(t) = e.callee.and_then(|c| node.scope.bind(net, c)) else {
                self.notes.unbound.add(|| format!("`{child_path}` calls subckt `{}`, which has no visible definition on this path (diagnostic `unresolved_subckt`): the trace stops there", e.callee.map_or("", |c| net.syms.name(c))));
                continue;
            };
            let ports = &net.defs[t.idx()].ports;
            let nodes = d.element_pins(e).len();
            if ports.len() != nodes {
                self.notes.mismatch.add(|| format!("`{child_path}` has {nodes} nodes, but subckt `{}` has {} ports: HSPICE rejects the deck (diagnostic `port_count_mismatch`); the trace stops there", net.def_display(t), ports.len()));
                continue;
            }
            // with `.` in instance names, the joined path can be the full
            // name of an instance that HSPICE creates first: then it names
            // that one, not this one
            if net.dotted_instances() {
                let same = walk(net, &child_path, Want::Instance).is_ok_and(|w| {
                    w.element() == Some((node.scope.def, ElemRef::Line(i as usize)))
                        && w.binding() == Some(t)
                });
                if !same {
                    self.notes.renamed.add(|| format!("`{child_path}` is the full name of another instance, which HSPICE creates first: HSPICE lists the instance of this step (`{x}` in `{}`) as circuit `.` (golden `hier_dotted_collision`), so a query with this path answers for the other instance", net.def_display(node.scope.def)));
                }
            }
            let port = ports[k as usize];
            let child = net.def_nets(t);
            let to_key = net.logical_net(&child, net.net_key(port)).key;
            let to = NetScope {
                scope: node.scope.child(net, t),
                path: child_path.clone(),
                up: None,
            };
            let hop = Hop {
                from_scope: node.path.clone(),
                from_net: from_net.to_owned(),
                via_instance: child_path,
                to_scope: to.path.clone(),
                to_net: child.name_for(to_key, port).to_owned(),
                direction: "down".to_owned(),
                depth: step.depth + 1,
                connectivity_incomplete: false,
            };
            next.push(Next {
                hop,
                to,
                key: to_key,
            });
        }
    }

    /// The steps up from net `step.key`, when the scope is on the chain of
    /// the start scope: from each port on the net to the net of the parent
    /// on that pin of the `X` line.
    fn up_hops(&mut self, step: &Step, next: &mut Vec<Next>) {
        let net = self.net;
        let node = &step.at;
        let Some(j) = node.up.filter(|&j| j > 0) else {
            return;
        };
        let Some((holder, xi)) = self.chain[j].xline else {
            return;
        };
        let parent = &self.chain[j - 1].at;
        let d = &net.defs[node.scope.def.idx()];
        let hd = &net.defs[holder.idx()];
        let x = &hd.elements[xi];
        let pins = hd.element_pins(x);
        let (nets, above) = (net.def_nets(node.scope.def), net.def_nets(parent.scope.def));
        let on_net = |port: Sym| net.logical_net(&nets, net.net_key(port)).key == step.key;
        let on_port = d.ports.iter().any(|&port| on_net(port));
        // as down: an `X` line whose node count is not the port count binds
        // no port
        let bound = if pins.len() == d.ports.len() {
            d.ports.as_slice()
        } else {
            &[]
        };
        if on_port && bound.is_empty() {
            self.notes.mismatch.add(|| format!("`{}` has {} nodes, but subckt `{}` has {} ports: HSPICE rejects the deck (diagnostic `port_count_mismatch`); the trace stops there", node.path, pins.len(), net.def_display(node.scope.def), d.ports.len()));
        }
        let from_net = net.syms.name(Sym(step.key));
        for (p, &port) in bound.iter().enumerate() {
            if !on_net(port) {
                continue;
            }
            let m = pins[p];
            let to_key = net.logical_net(&above, net.net_key(m)).key;
            let hop = Hop {
                from_scope: node.path.clone(),
                from_net: from_net.to_owned(),
                via_instance: node.path.clone(),
                to_scope: parent.path.clone(),
                to_net: above.name_for(to_key, m).to_owned(),
                direction: "up".to_owned(),
                depth: step.depth + 1,
                connectivity_incomplete: false,
            };
            next.push(Next {
                hop,
                to: parent.clone(),
                key: to_key,
            });
        }
    }

    /// Records the elements of types that the parser does not read on net
    /// `key` of `at`, and the lines of its definition that a load error
    /// skipped: whether there is any.
    fn record_incomplete(&mut self, at: &NetScope, key: u32) -> bool {
        let net = self.net;
        let def = at.scope.def;
        let d = &net.defs[def.idx()];
        let pins = net.logical_pins(&net.def_nets(def), key);
        let unparsed = net.unparsed_in(def, &pins);
        let names = unparsed
            .iter()
            .map(|&i| net.syms.name(d.elements[i].name).to_ascii_lowercase())
            .chain(net.skipped_in(def).map(str::to_owned));
        let mut any = false;
        for name in names {
            any = true;
            self.incomplete.total += 1;
            if self.incomplete.names.len() < MAX_LIMIT {
                self.incomplete.names.push(if at.path.is_empty() {
                    name
                } else {
                    format!("{}.{name}", at.path)
                });
            }
        }
        any
    }

    /// Notes net `key` of `at` (named `name`) when `.connect` statements
    /// of its definition join its nodes (the trace goes on from all of
    /// them), with the caveats of those statements in `.if` branches and
    /// in `.alter` blocks.
    fn note_joined(&mut self, at: &NetScope, key: u32, name: &str) {
        let net = self.net;
        let def = at.scope.def;
        if net.defs[def.idx()].connects.is_empty() {
            return;
        }
        let nets = net.def_nets(def);
        let logical = net.logical_net(&nets, key);
        for cn in logical.connected.iter().filter_map(|&k| nets.connected(k)) {
            self.notes
                .joined
                .add(|| net.connect_trace_note(cn, name, &at.path));
            if let Some(c) = net.connect_if_caveat(def, cn) {
                self.notes.joined_if.add(|| c);
            }
        }
        for c in net.connect_alter_caveats(&nets, key, key) {
            self.notes.joined_alter.add(|| c);
        }
    }

    /// The answer of the trace: its hops, and the caveats of where it
    /// stopped (one of each kind, then the step and depth limits, then the
    /// elements that can touch its nets beyond those listed), and of the
    /// nets that `.connect` joins.
    fn finish(self) -> Finished {
        let TraceNotes {
            unbound,
            mismatch,
            stopped,
            renamed,
            joined,
            joined_if,
            joined_alter,
        } = self.notes;
        let mut caveats: Vec<String> = [unbound, mismatch, stopped, renamed]
            .into_iter()
            .filter_map(Capped::done)
            .collect();
        if self.full {
            caveats.push(format!(
                "the trace stopped at {MAX_HOPS} steps before depth {}: trace from a deeper scope or with a smaller depth",
                self.depth
            ));
        }
        if self.cut {
            caveats.push(format!(
                "the trace stopped at depth {}: only a call cycle (diagnostic `subckt_cycle`, which HSPICE rejects) goes deeper",
                self.cap
            ));
        }
        let incomplete = self.incomplete;
        if incomplete.total > incomplete.names.len() {
            caveats.push(format!(
                "{} elements of types that the parser does not read, or element lines that a load error skipped, can touch the nets of the trace; `incomplete_due_to` lists {}",
                incomplete.total,
                incomplete.names.len()
            ));
        }
        caveats.extend(
            [joined, joined_if, joined_alter]
                .into_iter()
                .filter_map(Capped::done),
        );
        Finished {
            hops: self.hops,
            truncated: self.full || self.cut,
            incomplete,
            caveats,
        }
    }
}
