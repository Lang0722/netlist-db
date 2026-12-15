//! The voltages that a net can have, in three stages. Each is a flow
//! ([`crate::flow`]) on the states of the one before:
//!
//! 1. [`Sources`]: the nets that sources set. Ground is 0 V, a net of the
//!    rules has its range, and a source with a DC value puts its other net
//!    that far from a net that is set.
//! 2. [`Channels`], all of them: what a net can reach when the devices
//!    switch. A range passes through a resistor, an inductor, a 0 V source
//!    and the channel of a MOSFET, into the nets that no source sets.
//! 3. [`Channels`], only those that their gate holds on: what a net
//!    reaches whatever the signals do.
//!
//! A net that nothing reaches has no range. The stages are apart because
//! a range must not pass into a net that a source sets, so these nets are
//! found first; and which gate holds a channel on is read from the ranges
//! of stage 2.
//!
//! Left out: a source with another DC value than 0 between two nets that
//! no source sets, and the junctions of diodes and BJTs, pass nothing.
use crate::{
    design::{Cell, Design, Device, GROUND, Kind, Net, Polarity, mos},
    flow::{Flow, Hierarchy, Solved},
};
use std::collections::BTreeMap;

/// A voltage in microvolts: a whole number, so that two ranges are the
/// same or not.
pub type MicroVolts = i64;

pub fn microvolts(volts: f64) -> MicroVolts {
    (volts * 1e6).round() as MicroVolts
}

pub fn volts(microvolts: MicroVolts) -> f64 {
    microvolts as f64 / 1e6
}
/// The voltages of a net: from `lo` to `hi`, or none.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, Default)]
pub struct Range(Option<(MicroVolts, MicroVolts)>);

impl Range {
    pub const NONE: Range = Range(None);

    pub fn new(lo: MicroVolts, hi: MicroVolts) -> Range {
        Range(Some((lo.min(hi), lo.max(hi))))
    }

    pub fn point(at: MicroVolts) -> Range {
        Range(Some((at, at)))
    }

    /// The lowest and the highest voltage; `None` for no range.
    pub fn ends(self) -> Option<(MicroVolts, MicroVolts)> {
        self.0
    }

    /// One voltage only.
    pub fn is_point(self) -> bool {
        self.0.is_some_and(|(lo, hi)| lo == hi)
    }

    /// The range that holds this one and `other`.
    pub fn with(self, other: Range) -> Range {
        match (self.0, other.0) {
            (Some((a, b)), Some((c, d))) => Range(Some((a.min(c), b.max(d)))),
            (one, other) => Range(one.or(other)),
        }
    }

    /// This range, `by` higher.
    fn shifted(self, by: MicroVolts) -> Range {
        Range(self.0.map(|(lo, hi)| (lo + by, hi + by)))
    }
}

impl std::fmt::Display for Range {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self.0 {
            None => write!(f, "no voltage"),
            Some((lo, hi)) if lo == hi => write!(f, "{} V", volts(lo)),
            Some((lo, hi)) => write!(f, "{} V to {} V", volts(lo), volts(hi)),
        }
    }
}

/// The voltages of a net.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, Default)]
pub struct Volts {
    pub range: Range,
    /// Sources set the range: what passes through a device does not
    /// change it.
    pub set: bool,
}

impl Volts {
    /// Joins `more` into these. Returns whether they changed.
    fn join(&mut self, more: &Volts) -> bool {
        let joined = match (self.set, more.set) {
            (true, false) => *self,
            (false, true) => *more,
            _ => Volts {
                range: self.range.with(more.range),
                set: self.set,
            },
        };
        let changed = joined != *self;
        *self = joined;
        changed
    }
}

/// Stage 1: the nets that sources set (see the module).
pub struct Sources<'a> {
    pub design: &'a Design,
    /// The nets with a given range, by name in lowercase: a `.global`
    /// net, or a net of the root.
    pub given: &'a BTreeMap<String, Range>,
}

impl Flow for Sources<'_> {
    type Value = Volts;

    fn join(&self, value: &mut Volts, more: &Volts) -> bool {
        value.join(more)
    }

    fn seeds(&self, _node: u32, is_root: bool, cell: &Cell, out: &mut Vec<(Net, Volts)>) {
        let set = |range| Volts { range, set: true };
        out.push((GROUND, set(Range::point(0))));
        for &(global, net) in &cell.globals {
            if let Some(range) = self.given.get(&*self.design.globals[global as usize]) {
                out.push((net, set(*range)));
            }
        }
        if is_root {
            let named =
                |(name, range): (&String, &Range)| Some((cell.net_named(name)?, set(*range)));
            out.extend(self.given.iter().filter_map(named));
        }
    }

    fn device(&self, _node: u32, device: &Device, values: &[Volts], out: &mut Vec<(Net, Volts)>) {
        if device.kind != Kind::Vsource || !device.value.is_finite() {
            return;
        }
        let [plus, minus, ..] = device.pins;
        let dc = microvolts(device.value);
        for (from, to, by) in [(minus, plus, dc), (plus, minus, -dc)] {
            let (from, now) = (values[from as usize], values[to as usize]);
            // (only a net with no voltage yet: a loop of sources that do
            // not agree, which HSPICE rejects, keeps what it has)
            if from.set && !now.set {
                let range = from.range.shifted(by);
                out.push((to, Volts { range, set: true }));
            }
        }
    }
}

/// Stages 2 and 3: what passes through the devices (see the module).
pub struct Channels<'a, H> {
    /// The stage before, whose states this flow runs on.
    pub before: &'a Solved<'a, H, Volts>,
    /// `None`: every channel passes (stage 2). A threshold voltage: only
    /// a channel that its gate holds on passes (stage 3, on stage 2).
    pub held_on: Option<MicroVolts>,
}

impl<H: Hierarchy> Channels<'_, H> {
    /// A range passes between the [`ends`] of `device`, in the state
    /// `node` of the stage before.
    pub fn passes(&self, node: u32, device: &Device) -> bool {
        match (device.kind, self.held_on) {
            (Kind::Resistor | Kind::Inductor, _) | (Kind::Mos(_), None) => true,
            (Kind::Vsource, _) => device.value == 0.0,
            (Kind::Mos(polarity), Some(vth)) => {
                let before = &self.before.states[node as usize].values;
                let [d, g, s, _] = device.pins.map(|net| before[net as usize].range);
                held_on(polarity, [d, g, s], vth)
            }
            _ => false,
        }
    }
}

/// The gate holds the channel on: it has one voltage, more than `vth` on
/// the conducting side of the lowest (N) or highest (P) voltage of the
/// channel.
fn held_on(polarity: Polarity, [d, g, s]: [Range; 3], vth: MicroVolts) -> bool {
    let (Some((gate, _)), Some((lo, hi))) = (g.ends(), d.with(s).ends()) else {
        return false;
    };
    g.is_point()
        && match polarity {
            Polarity::N => gate - lo > vth,
            Polarity::P => hi - gate > vth,
            Polarity::Unknown => false,
        }
}

/// The two nets that `device` conducts between: the drain and the source
/// of a MOSFET, the two nodes of the others.
pub fn ends(device: &Device) -> [Net; 2] {
    match device.kind {
        Kind::Mos(_) => [device.pins[mos::D], device.pins[mos::S]],
        _ => [device.pins[0], device.pins[1]],
    }
}

impl<H: Hierarchy> Flow for Channels<'_, H> {
    type Value = Volts;

    fn join(&self, value: &mut Volts, more: &Volts) -> bool {
        value.join(more)
    }

    /// The nets that sources set. For stage 3, only those with one
    /// voltage: a supply, not a signal.
    fn seeds(&self, node: u32, _is_root: bool, _cell: &Cell, out: &mut Vec<(Net, Volts)>) {
        let before = &self.before.states[node as usize].values;
        for (net, volts) in before.iter().enumerate() {
            if volts.set && (self.held_on.is_none() || volts.range.is_point()) {
                out.push((net as Net, *volts));
            }
        }
    }

    fn device(&self, node: u32, device: &Device, values: &[Volts], out: &mut Vec<(Net, Volts)>) {
        if !self.passes(node, device) {
            return;
        }
        let [a, b] = ends(device);
        for (from, to) in [(a, b), (b, a)] {
            let range = values[from as usize].range;
            if range != Range::NONE {
                out.push((to, Volts { range, set: false }));
            }
        }
    }
}
