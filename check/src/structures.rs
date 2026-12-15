//! What each group of a design is: a static gate, a tri-state, a ratioed
//! stage, and whether it is in a loop.
//!
//! A group is read alone first ([`crate::conduct`]), and named from when
//! the nets that drive gates (its outputs) are pulled. Then the groups
//! around it are looked at: an input that an inverter makes from another
//! input is the opposite of it (the two gates of a transmission gate, a
//! clock and its inverse), and the group is read again with that known. A
//! latch node, which an input stage drives for one value of the clock and
//! a feedback stage for the other, floats without this and is static with
//! it.
use crate::{
    conduct::{Conduction, Pulls, Table, Tie, Unread, conduction},
    design::{Design, Kind as Device},
    flow::{Hierarchy, Solved},
    groups::{Group, Groups, NO_WAY, Place, Role, cell_at, gate_counts, groups, ways_out},
    volts::{MicroVolts, Volts},
};
use rustc_hash::FxHashMap;
use std::{fmt, rc::Rc};

/// The logic of a static gate with one output.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, PartialOrd, Ord)]
pub enum Gate {
    Inverter,
    /// With this many inputs
    Nand(u32),
    Nor(u32),
    Other,
}

/// What a group is.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, PartialOrd, Ord)]
pub enum Kind {
    /// For every value of the inputs, each output is pulled to one
    /// supply.
    Static(Gate),
    /// For some inputs nothing pulls an output: it floats, or keeps its
    /// charge.
    TriState,
    /// For some inputs both supplies pull an output.
    Ratioed,
    /// No path of channels leads from an output to a supply.
    Undriven,
    /// No net of its channels has a gate on it.
    NoLoad,
    /// No MOSFET: resistors, inductors, 0 V sources.
    Passive,
    /// A MOSFET with its drain and its source on supplies.
    BetweenSupplies,
    /// It is not read.
    Unread(Unread),
}

impl fmt::Display for Kind {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Kind::Static(Gate::Inverter) => write!(f, "inverter"),
            Kind::Static(Gate::Nand(inputs)) => write!(f, "nand{inputs}"),
            Kind::Static(Gate::Nor(inputs)) => write!(f, "nor{inputs}"),
            Kind::Static(Gate::Other) => write!(f, "static gate"),
            Kind::TriState => write!(f, "tri-state"),
            Kind::Ratioed => write!(f, "ratioed"),
            Kind::Undriven => write!(f, "undriven"),
            Kind::NoLoad => write!(f, "no load"),
            Kind::Passive => write!(f, "passive"),
            Kind::BetweenSupplies => write!(f, "between supplies"),
            Kind::Unread(Unread::Devices) => write!(f, "not read: too many devices"),
            Kind::Unread(Unread::Inputs) => write!(f, "not read: too many inputs"),
            Kind::Unread(Unread::Paths) => write!(f, "not read: too many paths"),
            Kind::Unread(Unread::Model) => write!(f, "not read: a model card is not found"),
        }
    }
}

/// What a group is, and how it was read.
#[derive(Debug, Clone)]
pub struct Structure {
    pub kind: Kind,
    /// An input of the group is a net of its own channels, or the output
    /// of a group that one of its nets drives: a latch, a keeper, a
    /// memory cell. (Seen from the group of the two that closes higher.)
    pub in_loop: bool,
    /// When its nodes are pulled; none for a group that is passive or not
    /// read.
    pub pulls: Option<Rc<Conduction>>,
    /// For each node of `pulls`: how many gates are on its nets.
    pub loads: Vec<u64>,
}

/// The groups of a design, and what each is.
pub struct Structures<'d> {
    pub groups: Groups<'d>,
    /// By state of the sources stage, for each group of
    /// [`Groups::closed`].
    pub found: Vec<Vec<Structure>>,
}

/// Finds and reads the groups of the design under `sources`, the sources
/// stage of the voltages.
pub fn structures<'d>(sources: &Solved<'d, Design, Volts>) -> Structures<'d> {
    let groups = groups(sources);
    let mut reader = Reader::new(sources, &groups);
    let alone = |(state, closed): (usize, &Vec<Group>)| {
        let read = |group| reader.read(state as u32, group, &[]);
        closed.iter().map(read).collect()
    };
    let mut found: Vec<Vec<Structure>> = groups.closed.iter().enumerate().map(alone).collect();
    for state in 0..found.len() {
        for at in 0..found[state].len() {
            let group = &groups.closed[state][at];
            let around = Around {
                reader: &reader,
                found: &found,
                state: state as u32,
            };
            let in_loop = around.in_loop(at as u32);
            let ties = match found[state][at].kind {
                Kind::TriState | Kind::Ratioed | Kind::Undriven => around.ties(at as u32),
                _ => Vec::new(),
            };
            if !ties.is_empty() {
                found[state][at] = reader.read(state as u32, group, &ties);
            }
            found[state][at].in_loop = in_loop;
        }
    }
    Structures { groups, found }
}

/// Reads groups one at a time.
struct Reader<'s, 'd> {
    sources: &'s Solved<'d, Design, Volts>,
    groups: &'s Groups<'d>,
    /// By cell (see [`gate_counts`] and [`ways_out`])
    gates: Vec<Vec<u64>>,
    ways_out: Vec<Vec<u32>>,
    /// A supply above this is a high one, for a group with one supply
    mid: MicroVolts,
    /// By body: what it reads as with no tie
    alone: Vec<Option<Result<Rc<Conduction>, Unread>>>,
    /// By state: the group of each net of the channels of the groups that
    /// close there
    drivers: Vec<FxHashMap<Place, u32>>,
}

impl<'s, 'd> Reader<'s, 'd> {
    fn new(sources: &'s Solved<'d, Design, Volts>, groups: &'s Groups<'d>) -> Self {
        let design = sources.under;
        let driver = |closed: &Vec<Group>| {
            let mut nets = FxHashMap::default();
            for (at, group) in closed.iter().enumerate() {
                let body = &groups.bodies[group.body as usize];
                for net in (0..body.nets.len()).filter(|&net| body.nets[net].1 == Role::Channel) {
                    nets.insert(group.place(body, net as u32), at as u32);
                }
            }
            nets
        };
        Reader {
            sources,
            groups,
            gates: gate_counts(design),
            ways_out: design.cells.iter().map(ways_out).collect(),
            mid: middle(sources),
            alone: vec![None; groups.bodies.len()],
            drivers: groups.closed.iter().map(driver).collect(),
        }
    }

    /// What the group `group` of the state `state` is, when `ties` are
    /// known of its inputs.
    fn read(&mut self, state: u32, group: &Group, ties: &[Tie]) -> Structure {
        let body = &self.groups.bodies[group.body as usize];
        let unread = |kind| Structure {
            kind,
            in_loop: false,
            pulls: None,
            loads: Vec::new(),
        };
        if body.cut == 0
            && body
                .devices
                .iter()
                .all(|m| !matches!(m.device.kind, Device::Mos(_)))
        {
            return unread(Kind::Passive);
        }
        let pulls = match ties {
            [] => {
                let alone = &mut self.alone[group.body as usize];
                alone
                    .get_or_insert_with(|| conduction(body, &[], self.mid).map(Rc::new))
                    .clone()
            }
            _ => conduction(body, ties, self.mid).map(Rc::new),
        };
        let pulls = match pulls {
            Ok(pulls) => pulls,
            Err(why) => return unread(Kind::Unread(why)),
        };
        let design = self.sources.under;
        let gates = |&net: &u32| {
            let place = group.place(body, net);
            let cell = cell_at(design, self.sources.cell(state), &place.path);
            self.gates[cell as usize][place.net as usize]
        };
        let loads: Vec<u64> = pulls
            .nodes
            .iter()
            .map(|node| node.nets.iter().map(gates).sum())
            .collect();
        Structure {
            kind: kind_of(&pulls, &loads),
            in_loop: false,
            pulls: Some(pulls),
            loads,
        }
    }

    /// The group that has the net `place` of the state `state` in its
    /// channels, when it closes in that state or below: how many calls of
    /// the path of `place` lead down to its state, that state, and its
    /// place there.
    fn driver(&self, state: u32, place: &Place) -> Option<(usize, u32, u32)> {
        let mut at = state;
        for calls in 0..=place.path.len() {
            let from_there = Place {
                path: place.path[calls..].into(),
                net: place.net,
            };
            if let Some(&group) = self.drivers[at as usize].get(&from_there) {
                return Some((calls, at, group));
            }
            if let Some(&call) = place.path.get(calls) {
                at = self.sources.states[at as usize].calls[call as usize];
            }
        }
        None
    }

    /// The net `place` of the state that `path` leads down to from
    /// `state`, as the highest state on that path has it.
    fn raised(&self, state: u32, path: &[u32], mut place: Place) -> Place {
        let design = self.sources.under;
        // the cell of each state on the path
        let mut cells = vec![self.sources.cell(state)];
        for &call in path {
            let above = *cells.last().expect("the first at least");
            cells.push(design.cell(above).calls[call as usize].cell);
        }
        let mut depth = path.len();
        while depth > 0 && place.path.is_empty() {
            let way = self.ways_out[cells[depth] as usize][place.net as usize];
            if way == NO_WAY {
                break;
            }
            depth -= 1;
            let call = &design.cell(cells[depth]).calls[path[depth] as usize];
            place.net = call.nets[way as usize];
        }
        Place {
            path: [&path[..depth], &*place.path].concat().into(),
            net: place.net,
        }
    }
}

/// The middle of the lowest and the highest supply of the design.
fn middle(sources: &Solved<'_, Design, Volts>) -> MicroVolts {
    let values = sources.states.iter().flat_map(|state| &state.values);
    let supplies = values.filter(|volts| volts.set && volts.range.is_point());
    let supplies = supplies.filter_map(|volts| Some(volts.range.ends()?.0));
    let (lowest, highest) = supplies.fold((0, 0), |(lo, hi), at| (lo.min(at), hi.max(at)));
    (lowest + highest) / 2
}

/// What a group is, from when its nodes are pulled (`loads`: the gates
/// on each node).
fn kind_of(pulls: &Conduction, loads: &[u64]) -> Kind {
    if pulls.nodes.is_empty() {
        return Kind::BetweenSupplies;
    }
    let pulled = |node: &Pulls| node.up.or(&node.down).or(&node.other);
    let loaded = pulls
        .nodes
        .iter()
        .zip(loads)
        .filter(|(_, loads)| **loads > 0);
    let mut outputs: Vec<&Pulls> = loaded.map(|(node, _)| node).collect();
    if outputs.is_empty() {
        // (a gate that drives a pin or a capacitor only is still a gate)
        let static_ones = pulls.nodes.iter().filter(|node| node.up == node.down.not());
        outputs = static_ones.collect();
    }
    if outputs.is_empty() {
        Kind::NoLoad
    } else if outputs
        .iter()
        .any(|node| !node.up.and(&node.down).is_never())
    {
        Kind::Ratioed
    } else if outputs.iter().all(|node| pulled(node).is_never()) {
        Kind::Undriven
    } else if outputs.iter().any(|node| !pulled(node).not().is_never()) {
        Kind::TriState
    } else {
        Kind::Static(match outputs[..] {
            [output] => gate(output, pulls.inputs.len() as u32),
            _ => Gate::Other,
        })
    }
}

/// The logic of a static gate with the output `output`, in a group of
/// `inputs` inputs.
fn gate(output: &Pulls, inputs: u32) -> Gate {
    // the inputs that the output reads, a bit each
    let reads = |input: &u32| output.up.depends_on(*input) || output.down.depends_on(*input);
    let read = (0..inputs)
        .filter(reads)
        .fold(0, |bits, input| bits | 1 << input);
    let all_ones = Table::when(inputs, read, read);
    let all_zeros = Table::when(inputs, read, 0);
    match read.count_ones() {
        _ if !output.other.is_never() => Gate::Other,
        1 if output.down == all_ones => Gate::Inverter,
        count if count > 1 && output.down == all_ones => Gate::Nand(count),
        count if count > 1 && output.up == all_zeros => Gate::Nor(count),
        _ => Gate::Other,
    }
}

/// The groups around those of a state.
struct Around<'r, 's, 'd> {
    reader: &'r Reader<'s, 'd>,
    found: &'r [Vec<Structure>],
    state: u32,
}

impl Around<'_, '_, '_> {
    /// The inputs of the group at `group` of the state `state`, which
    /// `calls` lead down to: where each is from the state of `self`.
    fn inputs(&self, calls: &[u32], state: u32, group: u32) -> Vec<Place> {
        let Some(pulls) = &self.found[state as usize][group as usize].pulls else {
            return Vec::new();
        };
        let reader = self.reader;
        let group = &reader.groups.closed[state as usize][group as usize];
        let body = &reader.groups.bodies[group.body as usize];
        let place = |&net: &u32| reader.raised(self.state, calls, group.place(body, net));
        pulls.inputs.iter().map(place).collect()
    }

    /// The input of the inverter that drives the net `place`, if one
    /// does.
    fn before_inverter(&self, place: &Place) -> Option<Place> {
        let (calls, state, group) = self.reader.driver(self.state, place)?;
        let inverter =
            self.found[state as usize][group as usize].kind == Kind::Static(Gate::Inverter);
        let mut inputs = self.inputs(&place.path[..calls], state, group);
        inputs.pop().filter(|_| inverter)
    }

    /// The inputs of the group at `at` that inverters make from another
    /// of its inputs.
    fn ties(&self, at: u32) -> Vec<Tie> {
        let Some(pulls) = &self.found[self.state as usize][at as usize].pulls else {
            return Vec::new();
        };
        let places = self.inputs(&[], self.state, at);
        let mut ties = Vec::new();
        for (net, place) in pulls.inputs.iter().zip(&places) {
            let (mut at, mut inverted) = (place.clone(), false);
            // (through a few inverters: a clock and its buffers)
            for _ in 0..4 {
                let Some(before) = self.before_inverter(&at) else {
                    break;
                };
                (at, inverted) = (before, !inverted);
                if let Some(other) = places.iter().position(|p| *p == at) {
                    ties.push(Tie {
                        net: *net,
                        other: pulls.inputs[other],
                        inverted,
                    });
                    break;
                }
            }
        }
        ties
    }

    /// Whether an input of the group at `at` comes from the group
    /// itself (see [`Structure::in_loop`]).
    fn in_loop(&self, at: u32) -> bool {
        let own =
            |place: &Place| self.reader.driver(self.state, place) == Some((0, self.state, at));
        let from_own = |place: &Place| {
            let driver = self.reader.driver(self.state, place);
            own(place)
                || driver.is_some_and(|(calls, state, group)| {
                    let inputs = self.inputs(&place.path[..calls], state, group);
                    inputs.iter().any(own)
                })
        };
        self.inputs(&[], self.state, at).iter().any(from_own)
    }
}
