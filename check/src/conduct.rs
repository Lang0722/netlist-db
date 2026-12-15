//! When a net of a group is pulled to a supply: for each value of the
//! inputs of the group, whether a path of channels that are on leads from
//! the net to the high supply, to the low supply, or to a signal.
//!
//! The inputs are the gate nets of the MOSFETs of the group. An N device
//! is on when its gate is 1, a P device when it is 0; a gate on a supply
//! is on or off for good. A resistor, an inductor and a 0 V source are
//! wires: the nets that they join are one *node*. Every path from a node
//! to a net that sources set is walked, and gives the values of the inputs
//! that turn it on.
//!
//! This reads the logic of a group from its topology alone: a static gate
//! is pulled up exactly when it is not pulled down, a node that nothing
//! pulls for some inputs can float, a node that both supplies pull has
//! contention.
use crate::{
    design::{Kind, NO_NET, Polarity, mos},
    groups::{Body, Role},
    volts::MicroVolts,
};

/// A group with more inputs is not read.
pub const MOST_INPUTS: usize = 12;
/// A group whose paths take more steps to walk is not read.
pub const MOST_STEPS: usize = 200_000;
/// A path through more devices is not walked.
const LONGEST: usize = 256;

/// True or false for each value of the inputs. In row `r`, input `i` has
/// the value of bit `i` of `r`.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Table {
    rows: Vec<u64>,
    inputs: u32,
}

/// Some inputs with a value each: the rows where a path is on.
#[derive(Debug, Clone, Copy, Default)]
struct Cube {
    /// The inputs that have a value, a bit each, and their values
    care: u32,
    ones: u32,
}

impl Table {
    pub fn never(inputs: u32) -> Table {
        let rows = vec![0; (1_usize << inputs).div_ceil(64)];
        Table { rows, inputs }
    }

    fn add(&mut self, when: Cube) {
        for row in 0..1_u32 << self.inputs {
            if row & when.care == when.ones {
                self.rows[row as usize / 64] |= 1 << (row % 64);
            }
        }
    }

    pub fn and(&self, other: &Table) -> Table {
        self.with(other, |a, b| a & b)
    }

    pub fn or(&self, other: &Table) -> Table {
        self.with(other, |a, b| a | b)
    }

    pub fn not(&self) -> Table {
        let mut table = self.with(self, |a, _| !a);
        if self.inputs < 6 {
            table.rows[0] &= (1 << (1 << self.inputs)) - 1;
        }
        table
    }

    fn with(&self, other: &Table, both: impl Fn(u64, u64) -> u64) -> Table {
        let rows = self.rows.iter().zip(&other.rows);
        Table {
            rows: rows.map(|(&a, &b)| both(a, b)).collect(),
            inputs: self.inputs,
        }
    }

    /// A row where it is true.
    pub fn some(&self) -> Option<u32> {
        let at = self.rows.iter().position(|&word| word != 0)?;
        Some(at as u32 * 64 + self.rows[at].trailing_zeros())
    }

    pub fn is_never(&self) -> bool {
        self.some().is_none()
    }

    /// True in the rows where the inputs with a bit in `care` have the
    /// values of their bits in `ones`.
    pub fn when(inputs: u32, care: u32, ones: u32) -> Table {
        let mut table = Table::never(inputs);
        table.add(Cube { care, ones });
        table
    }

    fn at(&self, row: u32) -> bool {
        self.rows[row as usize / 64] & (1 << (row % 64)) != 0
    }

    /// Whether the value of the input `input` changes it in some row.
    pub fn depends_on(&self, input: u32) -> bool {
        (0..1_u32 << self.inputs).any(|row| self.at(row) != self.at(row ^ (1 << input)))
    }
}

/// When a node of a group is pulled.
#[derive(Debug, Clone)]
pub struct Pulls {
    /// The nets of the node: indexes into [`Body::nets`].
    pub nets: Vec<u32>,
    /// To the high supply, and to the low one.
    pub up: Table,
    pub down: Table,
    /// To another net that sources set: a signal of the rules.
    pub other: Table,
    /// To the high supply through no N device, and to the low supply
    /// through no P device: with no threshold lost on the way.
    pub strong_up: Table,
    pub strong_down: Table,
}

/// What [`conduction`] reads from a group.
#[derive(Debug, Clone)]
pub struct Conduction {
    /// The nets of the inputs: indexes into [`Body::nets`].
    pub inputs: Vec<u32>,
    /// The nodes of the channels of the group.
    pub nodes: Vec<Pulls>,
}

/// Two gate nets of a group that are the same input, or (`inverted`) one
/// the opposite of the other.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub struct Tie {
    pub net: u32,
    pub other: u32,
    pub inverted: bool,
}

/// Why a group is not read.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, PartialOrd, Ord)]
pub enum Unread {
    /// More than [`crate::groups::LARGEST`] devices.
    Devices,
    /// More than [`MOST_INPUTS`] inputs.
    Inputs,
    /// More than [`MOST_STEPS`] steps on its paths.
    Paths,
    /// A MOSFET whose `.model` card is not found: N or P is not known.
    Model,
}

/// Where the channel of a device leads.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum To {
    Node(u32),
    High,
    Low,
    Signal,
}

/// A device that is on for some inputs, from a node.
#[derive(Debug, Clone, Copy)]
struct Step {
    to: To,
    /// The input that turns it on with its value; none for a wire
    when: Option<(u32, bool)>,
    polarity: Polarity,
}

/// Reads the group `body` (see the module). `ties` are the inputs that
/// are known to be one, and a supply above `mid` is a high one where the
/// group has one supply only.
pub fn conduction(body: &Body<'_>, ties: &[Tie], mid: MicroVolts) -> Result<Conduction, Unread> {
    if body.cut > 0 {
        return Err(Unread::Devices);
    }
    let high = HighFrom::new(body, mid);
    let mut inputs = Inputs::new(body.nets.len(), ties);
    let nodes = Nodes::of(body);
    let mut steps: Vec<Vec<Step>> = vec![Vec::new(); nodes.count];
    for member in &body.devices {
        let (Some([a, b]), Kind::Mos(polarity)) =
            (member.device.channel_pins(), member.device.kind)
        else {
            // (a wire: its two nets are one node, or it leads to a rail)
            nodes.wire(body, member.pins, &high, &mut steps);
            continue;
        };
        let gate = member.pins[mos::G];
        let on_at = match polarity {
            Polarity::N => true,
            Polarity::P => false,
            Polarity::Unknown => return Err(Unread::Model),
        };
        let when = match high.rail(body, gate) {
            Some(To::High) if on_at => None,
            Some(To::Low) if !on_at => None,
            Some(To::High | To::Low) => continue,
            _ => {
                let (input, inverted) = inputs.of(gate);
                Some((input, on_at != inverted))
            }
        };
        let ends = [member.pins[a], member.pins[b]].map(|net| nodes.to(body, net, &high));
        for (from, to) in [(ends[0], ends[1]), (ends[1], ends[0])] {
            if let To::Node(from) = from
                && to != To::Node(from)
            {
                steps[from as usize].push(Step { to, when, polarity });
            }
        }
    }
    if inputs.nets.len() > MOST_INPUTS {
        return Err(Unread::Inputs);
    }

    let mut walk = Walk {
        steps: &steps,
        on_path: vec![false; nodes.count],
        taken: 0,
        pulls: Vec::new(),
    };
    for nets in nodes.nets(body) {
        let never = Table::never(inputs.nets.len() as u32);
        let from = nodes.of_net[nets[0] as usize];
        walk.pulls.push(Pulls {
            nets,
            up: never.clone(),
            down: never.clone(),
            other: never.clone(),
            strong_up: never.clone(),
            strong_down: never,
        });
        walk.from(from, Cube::default(), [false; 2], 0)?;
    }
    Ok(Conduction {
        inputs: inputs.nets,
        nodes: walk.pulls,
    })
}

/// Which supply is a high one: one above the middle of the supplies that
/// the channels of the group end on.
struct HighFrom(MicroVolts);

impl HighFrom {
    fn new(body: &Body<'_>, mid: MicroVolts) -> HighFrom {
        let ends = body.devices.iter().filter_map(|member| {
            let pins = member.device.channel_pins()?;
            Some(pins.map(|pin| member.pins[pin]))
        });
        let supply = |net: u32| match body.nets[net as usize].1 {
            Role::Rail(range) if range.is_point() => range.ends().map(|(at, _)| at),
            _ => None,
        };
        let supplies: Vec<MicroVolts> = ends.flatten().filter_map(supply).collect();
        let lowest = supplies.iter().min().copied().unwrap_or(mid);
        let highest = supplies.iter().max().copied().unwrap_or(mid);
        HighFrom(if lowest < highest {
            (lowest + highest) / 2
        } else {
            mid
        })
    }

    /// What the net `net` is when sources set it: a high or a low supply,
    /// or a signal. `None` for a net that no source sets.
    fn rail(&self, body: &Body<'_>, net: u32) -> Option<To> {
        let Role::Rail(range) = body.nets[net as usize].1 else {
            return None;
        };
        Some(match range.ends() {
            Some((lo, hi)) if lo == hi && lo > self.0 => To::High,
            Some((lo, hi)) if lo == hi => To::Low,
            _ => To::Signal,
        })
    }
}

/// The inputs of a group: its gate nets, where those that a tie joins are
/// one input.
struct Inputs {
    /// For each net of the body: a net that it is tied to, and whether it
    /// is its opposite. A net with no tie is tied to itself.
    tied: Vec<(u32, bool)>,
    /// The number of the input of a net that stands for an input
    number: Vec<Option<u32>>,
    nets: Vec<u32>,
}

impl Inputs {
    fn new(nets: usize, ties: &[Tie]) -> Inputs {
        let mut inputs = Inputs {
            tied: (0..nets as u32).map(|net| (net, false)).collect(),
            number: vec![None; nets],
            nets: Vec::new(),
        };
        for tie in ties {
            let ((a, a_inverted), (b, b_inverted)) = (inputs.end(tie.net), inputs.end(tie.other));
            // (two nets that are tied both ways already stay as they are)
            if a != b {
                inputs.tied[a as usize] = (b, a_inverted != (b_inverted != tie.inverted));
            }
        }
        inputs
    }

    /// The net that stands for the input of `net`, and whether `net` is
    /// its opposite.
    fn end(&self, mut net: u32) -> (u32, bool) {
        let mut inverted = false;
        while self.tied[net as usize].0 != net {
            inverted ^= self.tied[net as usize].1;
            net = self.tied[net as usize].0;
        }
        (net, inverted)
    }

    /// The number of the input of the gate net `net`, and whether the
    /// net is the opposite of that input.
    fn of(&mut self, net: u32) -> (u32, bool) {
        let (end, inverted) = self.end(net);
        let next = self.nets.len() as u32;
        let number = *self.number[end as usize].get_or_insert(next);
        if number == next {
            self.nets.push(end);
        }
        (number, inverted)
    }
}

/// The nodes of a group: the nets of its channels, where those that a
/// wire joins are one.
struct Nodes {
    /// For each net of the body: its node; [`NO_NET`] for a net that is
    /// not of the channels
    of_net: Vec<u32>,
    count: usize,
}

impl Nodes {
    fn of(body: &Body<'_>) -> Nodes {
        let channel = |net: u32| body.nets[net as usize].1 == Role::Channel;
        // each net leads to a net of its node; the last one to itself
        let mut same: Vec<u32> = (0..body.nets.len() as u32).collect();
        let end = |same: &[u32], mut net: u32| {
            while same[net as usize] != net {
                net = same[net as usize];
            }
            net
        };
        for member in &body.devices {
            if let (Some([a, b]), false) =
                (member.device.channel_pins(), is_mos(member.device.kind))
            {
                let (a, b) = (member.pins[a], member.pins[b]);
                if channel(a) && channel(b) {
                    let (a, b) = (end(&same, a), end(&same, b));
                    same[a as usize] = b;
                }
            }
        }
        let mut nodes = Nodes {
            of_net: vec![NO_NET; body.nets.len()],
            count: 0,
        };
        for net in (0..body.nets.len() as u32).filter(|&net| channel(net)) {
            let end = end(&same, net) as usize;
            if nodes.of_net[end] == NO_NET {
                nodes.of_net[end] = nodes.count as u32;
                nodes.count += 1;
            }
            nodes.of_net[net as usize] = nodes.of_net[end];
        }
        nodes
    }

    /// The nets of each node.
    fn nets(&self, body: &Body<'_>) -> Vec<Vec<u32>> {
        let mut nets = vec![Vec::new(); self.count];
        for net in 0..body.nets.len() {
            if self.of_net[net] != NO_NET {
                nets[self.of_net[net] as usize].push(net as u32);
            }
        }
        nets
    }

    /// Where a channel that ends on `net` leads.
    fn to(&self, body: &Body<'_>, net: u32, high: &HighFrom) -> To {
        high.rail(body, net)
            .unwrap_or(To::Node(self.of_net[net as usize]))
    }

    /// Adds the steps of a wire with the pins `pins`: from a node to a
    /// rail. (Between two nodes it made them one.)
    fn wire(&self, body: &Body<'_>, pins: [u32; 4], high: &HighFrom, steps: &mut [Vec<Step>]) {
        let ends = [pins[0], pins[1]].map(|net| self.to(body, net, high));
        for (from, to) in [(ends[0], ends[1]), (ends[1], ends[0])] {
            if let (To::Node(from), To::High | To::Low | To::Signal) = (from, to) {
                steps[from as usize].push(Step {
                    to,
                    when: None,
                    polarity: Polarity::Unknown,
                });
            }
        }
    }
}

fn is_mos(kind: Kind) -> bool {
    matches!(kind, Kind::Mos(_))
}

/// The walk of every path from a node to the rails.
struct Walk<'s> {
    /// By node
    steps: &'s [Vec<Step>],
    on_path: Vec<bool>,
    taken: usize,
    /// The last one is of the node that the walk is from
    pulls: Vec<Pulls>,
}

impl Walk<'_> {
    /// Walks on from `node`, which a path reaches when the inputs are
    /// `when`, through an N device and a P device or not (`through`).
    fn from(
        &mut self,
        node: u32,
        when: Cube,
        through: [bool; 2],
        length: usize,
    ) -> Result<(), Unread> {
        self.taken += 1;
        if self.taken > MOST_STEPS || length > LONGEST {
            return Err(Unread::Paths);
        }
        self.on_path[node as usize] = true;
        let steps = self.steps;
        for step in &steps[node as usize] {
            let mut when = when;
            if let Some((input, value)) = step.when {
                let bit = 1 << input;
                // (an input cannot be 0 for one device and 1 for another)
                if when.care & bit != 0 && (when.ones & bit != 0) != value {
                    continue;
                }
                when.care |= bit;
                when.ones |= if value { bit } else { 0 };
            }
            let [n, p] = through;
            let through = [
                n || step.polarity == Polarity::N,
                p || step.polarity == Polarity::P,
            ];
            let pulls = self
                .pulls
                .last_mut()
                .expect("the node that the walk is from");
            match step.to {
                To::Node(next) if !self.on_path[next as usize] => {
                    self.from(next, when, through, length + 1)?;
                }
                To::Node(_) => {}
                To::High => {
                    pulls.up.add(when);
                    if !through[0] {
                        pulls.strong_up.add(when);
                    }
                }
                To::Low => {
                    pulls.down.add(when);
                    if !through[1] {
                        pulls.strong_down.add(when);
                    }
                }
                To::Signal => pulls.other.add(when),
            }
        }
        self.on_path[node as usize] = false;
        Ok(())
    }
}
