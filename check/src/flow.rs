//! The one algorithm under the checks: a value for every net of the
//! design, found without expanding the design.
//!
//! A [`Flow`] says what a value is, how two values of a net join into one,
//! which nets have a value of their own, and what a device gives the nets
//! on its pins from the values on them. [`solve`] finds the least values
//! that hold all of that.
//!
//! It solves a cell for the values that come in on its boundary: the
//! devices of the cell are run until nothing changes, each call is solved
//! for the values on its nets (the same way, one level down), and what
//! comes back out on the boundary of the cell called joins the nets of the
//! call. A device or a call runs again only when a net on it changed, and
//! this goes on until the cell is quiet. A cell with the same values
//! coming in is solved once, whatever number of instances it has: that is
//! a [`State`].
//!
//! The states are a hierarchy again ([`Hierarchy`]): a state calls the
//! states of its calls. So a second flow can run on the states of a first
//! one, and read the values of the first one for the cell it is in.
//!
//! A flow must only grow a value when it joins, and must have no endless
//! chain of growing values: then [`solve`] ends, with the same values in
//! whatever order it runs.
use crate::design::{Cell, CellId, Design, Device, NO_NET, Net};
use rustc_hash::FxHashMap;
use std::hash::Hash;

/// A design, or the states of a flow that ran on one: nodes that call
/// nodes, each a cell of the design.
pub trait Hierarchy {
    fn design(&self) -> &Design;
    fn root(&self) -> u32;
    /// The cell of the node `node`.
    fn cell(&self, node: u32) -> CellId;
    /// The node that call `call` of the node `node` makes.
    fn callee(&self, node: u32, call: usize) -> u32;
}

impl Hierarchy for Design {
    fn design(&self) -> &Design {
        self
    }

    fn root(&self) -> u32 {
        self.root
    }

    fn cell(&self, node: u32) -> CellId {
        node
    }

    fn callee(&self, node: u32, call: usize) -> u32 {
        self.cells[node as usize].calls[call].cell
    }
}

/// What [`solve`] finds for the nets (see the module).
pub trait Flow {
    /// The value of a net. Its default is the value of a net that nothing
    /// reaches.
    type Value: Clone + Eq + Hash + Default;

    /// Joins `more` into `value`. Returns whether `value` changed.
    fn join(&self, value: &mut Self::Value, more: &Self::Value) -> bool;

    /// Adds to `out` the nets of `cell` that have a value of their own.
    /// `node` is the node of the hierarchy that the flow runs on, and
    /// `is_root` tells whether it is its root.
    fn seeds(&self, node: u32, is_root: bool, cell: &Cell, out: &mut Vec<(Net, Self::Value)>);

    /// Adds to `out` what `device` gives the nets on its pins, when the
    /// nets of its cell have the values `values`.
    fn device(
        &self,
        node: u32,
        device: &Device,
        values: &[Self::Value],
        out: &mut Vec<(Net, Self::Value)>,
    );
}

/// A cell, solved for the values that come in on its boundary.
#[derive(Debug, Clone)]
pub struct State<V> {
    /// The node of the hierarchy that the flow ran on.
    pub node: u32,
    /// The value of each net of the cell.
    pub values: Vec<V>,
    /// The state of each call of the cell.
    pub calls: Vec<u32>,
    /// How many instances of the design are in this state. 0: a state
    /// that the solving went through, which no instance ends in.
    pub copies: u64,
    /// An instance in this state: the state above, and the place of the
    /// call there.
    pub from: Option<(u32, u32)>,
}

/// The values that a flow gives the design under `under`.
pub struct Solved<'h, H, V> {
    pub under: &'h H,
    /// A state comes after the states that it calls; the root is the last.
    pub states: Vec<State<V>>,
}

impl<H: Hierarchy, V> Solved<'_, H, V> {
    /// The states that instances of the design are in, with their
    /// indexes.
    pub fn live(&self) -> impl Iterator<Item = (u32, &State<V>)> {
        let live = self.states.iter().enumerate().filter(|(_, s)| s.copies > 0);
        live.map(|(at, state)| (at as u32, state))
    }

    /// The path of an instance in the state `state`, as HSPICE names it
    /// (`x1.x2`); empty for the root.
    pub fn path_of(&self, state: u32) -> String {
        let mut names = Vec::new();
        let mut at = state;
        while let Some((above, call)) = self.states[at as usize].from {
            let cell = self.design().cell(self.cell(above));
            names.push(&*cell.calls[call as usize].name);
            at = above;
        }
        names.reverse();
        names.join(".")
    }
}

impl<H: Hierarchy, V> Hierarchy for Solved<'_, H, V> {
    fn design(&self) -> &Design {
        self.under.design()
    }

    fn root(&self) -> u32 {
        (self.states.len() - 1) as u32
    }

    fn cell(&self, node: u32) -> CellId {
        self.under.cell(self.states[node as usize].node)
    }

    fn callee(&self, node: u32, call: usize) -> u32 {
        self.states[node as usize].calls[call]
    }
}

/// Solves `flow` on `under` (see the module).
pub fn solve<'h, H: Hierarchy, F: Flow>(under: &'h H, flow: &F) -> Solved<'h, H, F::Value> {
    let mut solver = Solver {
        under,
        flow,
        states: Vec::new(),
        known: FxHashMap::default(),
    };
    let root = under.root();
    let boundary = under.design().cell(under.cell(root)).boundary.len();
    solver.state(root, vec![F::Value::default(); boundary]);
    let mut states = solver.states;
    count_copies(&mut states);
    Solved { under, states }
}

/// Counts the instances in each state, from the root (the last one) down,
/// and notes one of them.
fn count_copies<V>(states: &mut [State<V>]) {
    if let Some(root) = states.last_mut() {
        root.copies = 1;
    }
    // (a state is after the states that it calls)
    for above in (0..states.len()).rev() {
        let copies = states[above].copies;
        if copies == 0 {
            continue;
        }
        for call in 0..states[above].calls.len() {
            let below = &mut states[states[above].calls[call] as usize];
            below.copies = below.copies.saturating_add(copies);
            below.from.get_or_insert((above as u32, call as u32));
        }
    }
}

/// No state yet.
const NONE: u32 = u32::MAX;

struct Solver<'h, H, F: Flow> {
    under: &'h H,
    flow: &'h F,
    states: Vec<State<F::Value>>,
    /// The state of a node for the values that come in on its boundary
    known: FxHashMap<(u32, Vec<F::Value>), u32>,
}

impl<H: Hierarchy, F: Flow> Solver<'_, H, F> {
    /// The state of `node` when `inflow` comes in on its boundary.
    fn state(&mut self, node: u32, inflow: Vec<F::Value>) -> u32 {
        let key = (node, inflow);
        if let Some(&state) = self.known.get(&key) {
            return state;
        }
        let design = self.under.design();
        let cell = design.cell(self.under.cell(node));
        let mut values = vec![F::Value::default(); cell.nets.len()];
        let mut calls = vec![NONE; cell.calls.len()];
        // the values to join, the nets that changed, and the calls to
        // solve: at first all, then those on a net that changed
        let mut news: Vec<(Net, F::Value)> = Vec::new();
        let mut changed: Vec<Net> = Vec::new();
        let mut to_solve: Vec<u32> = (0..cell.calls.len() as u32).rev().collect();
        let mut waits = vec![true; cell.calls.len()];
        let is_root = node == self.under.root();
        self.flow.seeds(node, is_root, cell, &mut news);
        news.extend(on_boundary(&cell.boundary, &key.1));
        loop {
            self.join(&mut values, &mut news, &mut changed);
            while let Some(net) = changed.pop() {
                for &device in cell.devices_on(net) {
                    let device = &cell.devices[device as usize];
                    self.flow.device(node, device, &values, &mut news);
                }
                for &call in cell.calls_on(net) {
                    if !std::mem::replace(&mut waits[call as usize], true) {
                        to_solve.push(call);
                    }
                }
                self.join(&mut values, &mut news, &mut changed);
            }
            let Some(at) = to_solve.pop() else {
                break;
            };
            waits[at as usize] = false;
            let (at, call) = (at as usize, &cell.calls[at as usize]);
            let called = design.cell(call.cell);
            let into = called.boundary.iter().zip(&call.nets);
            let into = into.map(|(&inside, &net)| match inside {
                NO_NET => F::Value::default(),
                _ => values[net as usize].clone(),
            });
            let below = self.state(self.under.callee(node, at), into.collect());
            // (the same state as before gives nothing new)
            if calls[at] != below {
                calls[at] = below;
                let out = &self.states[below as usize].values;
                let out = called.boundary.iter().map(|&inside| match inside {
                    NO_NET => F::Value::default(),
                    _ => out[inside as usize].clone(),
                });
                news.extend(call.nets.iter().copied().zip(out));
            }
        }
        self.states.push(State {
            node,
            values,
            calls,
            copies: 0,
            from: None,
        });
        let state = (self.states.len() - 1) as u32;
        self.known.insert(key, state);
        state
    }

    /// Joins `news` into `values`, and adds the nets that changed to
    /// `changed`.
    fn join(
        &self,
        values: &mut [F::Value],
        news: &mut Vec<(Net, F::Value)>,
        changed: &mut Vec<Net>,
    ) {
        for (net, value) in news.drain(..) {
            if self.flow.join(&mut values[net as usize], &value) {
                changed.push(net);
            }
        }
    }
}

/// The values `inflow` on the nets `boundary` of a cell, each with its
/// net.
fn on_boundary<'c, V: Clone>(
    boundary: &'c [Net],
    inflow: &'c [V],
) -> impl Iterator<Item = (Net, V)> + 'c {
    let ways_in = boundary
        .iter()
        .zip(inflow)
        .filter(|(net, _)| **net != NO_NET);
    ways_in.map(|(&net, value)| (net, value.clone()))
}
