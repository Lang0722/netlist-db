//! The checks. Those of a device read the voltages that the flows gave
//! its nets ([`crate::volts`]), in each state that instances of the
//! design are in. Those of a net read when its group pulls it
//! ([`crate::structures`]). A finding names one instance and says how many
//! instances it stands for.
use crate::{
    design::{Design, Device, Kind as DeviceKind, Net, Polarity},
    flow::{Hierarchy, Solved, solve},
    groups::{Body, Group, cell_at, name},
    structures::{Kind, Structure, Structures, structures},
    volts::{Channels, MicroVolts, Range, Sources, Volts, microvolts, volts},
};
use serde::{Deserialize, Serialize};
use std::collections::BTreeMap;

/// What the checks are told about the design.
#[derive(Debug, Clone, Deserialize)]
#[serde(default, deny_unknown_fields)]
pub struct Rules {
    /// The voltage of each supply net, by name: a `.global` net, or a net
    /// of the top. (A source with a DC value needs no entry: the checks
    /// read it.)
    pub supplies: BTreeMap<String, f64>,
    /// The lowest and the highest voltage of each net of the top that
    /// something outside of the netlist drives: an input.
    pub signals: BTreeMap<String, [f64; 2]>,
    /// A MOSFET is held on when its gate has one voltage, more than this
    /// far on the conducting side of its channel (`dc_path`).
    pub vth: f64,
    /// The limits of the devices, by model.
    pub limits: Vec<Limit>,
    /// The checks that are not reported, by name.
    pub skip: Vec<String>,
}

impl Default for Rules {
    fn default() -> Self {
        Rules {
            supplies: BTreeMap::new(),
            signals: BTreeMap::new(),
            vth: 0.3,
            limits: Vec::new(),
            skip: Vec::new(),
        }
    }
}

/// The limits of the MOSFETs whose model name matches `model`.
#[derive(Debug, Clone, Default, Deserialize)]
#[serde(default, deny_unknown_fields)]
pub struct Limit {
    /// A model name; `*` stands for any characters.
    pub model: String,
    /// The most volts between gate and source, gate and drain, drain and
    /// source (`over_voltage`).
    pub vgs: Option<f64>,
    pub vgd: Option<f64>,
    pub vds: Option<f64>,
    /// The least and the most `w` and `l` (`size`).
    pub w: Option<[f64; 2]>,
    pub l: Option<[f64; 2]>,
}

/// One device or one net that a check found.
#[derive(Debug, Clone, PartialEq, Serialize)]
pub struct Finding {
    /// `floating_gate`, `bulk_forward`, `over_voltage`, `size` and
    /// `dc_path` of a device; `floating_node`, `contention`, `weak_high`
    /// and `weak_low` of a net.
    pub check: &'static str,
    /// The subckt that holds it; empty for the top level.
    pub cell: String,
    /// The path of one instance of the device or the net.
    pub path: String,
    /// How many instances this finding stands for.
    pub copies: u64,
    pub what: String,
}

/// How many groups of the design are one structure.
#[derive(Debug, Clone, PartialEq, Serialize)]
pub struct Census {
    /// The name of a [`Kind`]; `, in a loop` after it for the groups of a
    /// latch, a keeper or a memory cell.
    pub structure: String,
    pub instances: u64,
}

/// What [`run`] found.
#[derive(Debug, Clone, Default, Serialize)]
pub struct Report {
    pub findings: Vec<Finding>,
    /// The groups of the design ([`crate::groups`]), by what they are.
    pub structures: Vec<Census>,
    /// What the checks did not read.
    pub notes: Vec<String>,
}

/// Runs every check on `design`.
pub fn run(design: &Design, rules: &Rules) -> Report {
    let given = given(rules);
    // the three stages of the voltages (see `volts`)
    let sources = solve(
        design,
        &Sources {
            design,
            given: &given,
        },
    );
    let all = Channels {
        before: &sources,
        held_on: None,
    };
    let reach = solve(&sources, &all);
    let always = Channels {
        before: &reach,
        held_on: Some(microvolts(rules.vth)),
    };
    let held = solve(&reach, &always);

    let mut findings = Vec::new();
    for (at, state) in reach.live() {
        for device in &design.cell(reach.cell(at)).devices {
            let DeviceKind::Mos(polarity) = device.kind else {
                continue;
            };
            let [d, g, s, b] = device.pins.map(|net| range(&state.values, net));
            let mut found = Found::new();
            floating_gate(g, &mut found);
            bulk_forward(polarity, [d, s, b], &mut found);
            for limit in limits_of(rules, device) {
                over_voltage(limit, [d, g, s], &mut found);
                size(limit, device, &mut found);
            }
            let found = found.into_iter();
            findings.extend(found.map(|(check, what)| finding(&reach, at, device, check, what)));
        }
    }
    for (at, state) in held.live() {
        for device in &design.cell(held.cell(at)).devices {
            let Some(ends) = device
                .channel()
                .filter(|_| always.passes(state.node, device))
            else {
                continue;
            };
            if let Some(what) = dc_path(ends.map(|net| state.values[net as usize])) {
                findings.push(finding(&held, at, device, "dc_path", what));
            }
        }
    }
    let structures = structures(&sources);
    for (at, _) in sources.live() {
        let groups = structures.groups.closed[at as usize].iter();
        for (group, structure) in groups.zip(&structures.found[at as usize]) {
            let body = &structures.groups.bodies[group.body as usize];
            let seen = Seen {
                sources: &sources,
                state: at,
                group,
                body,
            };
            nodes(&seen, structure, &mut findings);
        }
    }
    findings.retain(|finding| !rules.skip.iter().any(|skip| skip == finding.check));
    findings.sort_by(|a, b| (&a.path, a.check).cmp(&(&b.path, b.check)));
    Report {
        findings,
        structures: census(&sources, &structures),
        notes: design.notes.clone(),
    }
}

/// A group, from the state where it closes.
struct Seen<'a, 'd> {
    sources: &'a Solved<'d, Design, Volts>,
    state: u32,
    group: &'a Group,
    body: &'a Body<'d>,
}

impl Seen<'_, '_> {
    /// The name of the net `net` of the body, from the top of the design.
    fn net(&self, net: u32) -> String {
        let design = self.sources.under;
        let place = self.group.place(self.body, net);
        let cell = self.sources.cell(self.state);
        let tail = &design.cell(cell_at(design, cell, &place.path)).nets[place.net as usize];
        let above = self.sources.path_of(self.state);
        let dot = if above.is_empty() { "" } else { "." };
        format!("{above}{dot}{}", name(design, cell, &place.path, tail))
    }

    /// The values of the inputs `inputs` in the row `row` of a table:
    /// `a=1, b=0`.
    fn values(&self, inputs: &[u32], row: u32) -> String {
        let value = |(at, &net): (usize, &u32)| format!("{}={}", self.net(net), (row >> at) & 1);
        let values: Vec<String> = inputs.iter().enumerate().map(value).collect();
        match values.is_empty() {
            true => "always".to_owned(),
            false => format!("when {}", values.join(", ")),
        }
    }
}

/// The checks of the nodes of a group that have gates on them:
/// - `floating_node`: for some inputs, nothing pulls the node;
/// - `contention`: for some inputs, both supplies pull it;
/// - `weak_high`, `weak_low`: for some inputs, it is pulled up through N
///   devices only, or down through P devices only, which lose a threshold.
fn nodes(seen: &Seen<'_, '_>, structure: &Structure, findings: &mut Vec<Finding>) {
    let Some(pulls) = &structure.pulls else {
        return;
    };
    for (node, &gates) in pulls.nodes.iter().zip(&structure.loads) {
        let pulled = node.up.or(&node.down).or(&node.other);
        // (a node that nothing ever pulls: `floating_gate` has its gates)
        if gates == 0 || pulled.is_never() {
            continue;
        }
        let checks = [
            ("floating_node", pulled.not(), "nothing pulls it"),
            (
                "contention",
                node.up.and(&node.down),
                "both supplies pull it",
            ),
            (
                "weak_high",
                node.up.and(&node.strong_up.not()).and(&node.down.not()),
                "only N devices pull it up",
            ),
            (
                "weak_low",
                node.down.and(&node.strong_down.not()).and(&node.up.not()),
                "only P devices pull it down",
            ),
        ];
        for (check, when, what) in checks {
            let Some(row) = when.some() else {
                continue;
            };
            let sources = seen.sources;
            findings.push(Finding {
                check,
                cell: sources
                    .design()
                    .cell(sources.cell(seen.state))
                    .name
                    .to_string(),
                path: seen.net(node.nets[0]),
                copies: sources.states[seen.state as usize].copies,
                what: format!("{what} {}", seen.values(&pulls.inputs, row)),
            });
        }
    }
}

/// How many groups of each kind the design has.
fn census(sources: &Solved<'_, Design, Volts>, structures: &Structures<'_>) -> Vec<Census> {
    let mut counts: BTreeMap<(Kind, bool), u64> = BTreeMap::new();
    for (at, state) in sources.live() {
        for structure in &structures.found[at as usize] {
            *counts
                .entry((structure.kind, structure.in_loop))
                .or_default() += state.copies;
        }
    }
    let census = |((kind, in_loop), instances): ((Kind, bool), u64)| Census {
        structure: format!("{kind}{}", if in_loop { ", in a loop" } else { "" }),
        instances,
    };
    counts.into_iter().map(census).collect()
}

/// The nets of `rules` with their ranges, by name in lowercase.
pub fn given(rules: &Rules) -> BTreeMap<String, Range> {
    let supplies = rules.supplies.iter().map(|(name, v)| (name, [*v, *v]));
    let signals = rules.signals.iter().map(|(name, ends)| (name, *ends));
    let range = |[lo, hi]: [f64; 2]| Range::new(microvolts(lo), microvolts(hi));
    let all = supplies.chain(signals);
    all.map(|(name, ends)| (name.to_lowercase(), range(ends)))
        .collect()
}

/// The range of `net`; none for a pin that the line does not have.
fn range(values: &[Volts], net: Net) -> Range {
    values
        .get(net as usize)
        .map_or(Range::NONE, |volts| volts.range)
}

/// The finding of `check` on `device`, in the state `at` of `solved`.
fn finding<H: Hierarchy>(
    solved: &Solved<'_, H, Volts>,
    at: u32,
    device: &Device,
    check: &'static str,
    what: String,
) -> Finding {
    let above = solved.path_of(at);
    let dot = if above.is_empty() { "" } else { "." };
    Finding {
        check,
        cell: solved.design().cell(solved.cell(at)).name.to_string(),
        path: format!("{above}{dot}{}", device.name),
        copies: solved.states[at as usize].copies,
        what,
    }
}

/// What the checks of one device found: the name of the check, and what
/// is wrong.
type Found = Vec<(&'static str, String)>;

/// The limits of `rules` for `device`.
fn limits_of<'r>(rules: &'r Rules, device: &Device) -> impl Iterator<Item = &'r Limit> {
    let model = device.model.as_deref().unwrap_or_default().to_owned();
    rules
        .limits
        .iter()
        .filter(move |limit| matches(&limit.model, &model))
}

/// `name` matches `pattern`, where `*` stands for any characters; letter
/// case does not count.
fn matches(pattern: &str, name: &str) -> bool {
    let (pattern, name) = (pattern.to_lowercase(), name.to_lowercase());
    let Some((start, rest)) = pattern.split_once('*') else {
        return pattern == name;
    };
    let Some(mut name) = name.strip_prefix(start) else {
        return false;
    };
    let mut parts: Vec<&str> = rest.split('*').collect();
    let end = parts.pop().unwrap_or_default();
    for part in parts {
        match name.find(part) {
            Some(at) => name = &name[at + part.len()..],
            None => return false,
        }
    }
    name.ends_with(end)
}

/// Nothing sets the voltage of the gate: no path of devices leads from it
/// to a supply or to a driven net.
fn floating_gate(gate: Range, found: &mut Found) {
    if gate == Range::NONE {
        found.push((
            "floating_gate",
            "no path from the gate to a supply".to_owned(),
        ));
    }
}

/// The bulk can be forward biased: above the drain or the source of an N
/// device, below those of a P device.
fn bulk_forward(polarity: Polarity, [d, s, b]: [Range; 3], found: &mut Found) {
    let (Some((bulk_lo, bulk_hi)), Some((lo, hi))) = (b.ends(), d.with(s).ends()) else {
        return;
    };
    let by = match polarity {
        Polarity::N => bulk_hi - lo,
        Polarity::P => hi - bulk_lo,
        Polarity::Unknown => 0,
    };
    if by > 0 {
        let what = format!(
            "the bulk ({b}) can be {} V forward of the channel ({})",
            volts(by),
            d.with(s)
        );
        found.push(("bulk_forward", what));
    }
}

/// The most volts that can be between two nets with the ranges `a` and
/// `b`; `None` when one has no range.
fn most_between(a: Range, b: Range) -> Option<MicroVolts> {
    let ((a_lo, a_hi), (b_lo, b_hi)) = (a.ends()?, b.ends()?);
    Some((a_hi - b_lo).max(b_hi - a_lo))
}

/// Two pins can be farther apart than the limit of the model allows.
fn over_voltage(limit: &Limit, [d, g, s]: [Range; 3], found: &mut Found) {
    let pairs = [
        ("vgs", limit.vgs, g, s),
        ("vgd", limit.vgd, g, d),
        ("vds", limit.vds, d, s),
    ];
    for (name, most, a, b) in pairs {
        let (Some(most), Some(can_be)) = (most, most_between(a, b)) else {
            continue;
        };
        if can_be > microvolts(most) {
            let what = format!("{name} can be {} V, the limit is {most} V", volts(can_be));
            found.push(("over_voltage", what));
        }
    }
}

/// `w` or `l` is outside of the limits of the model.
fn size(limit: &Limit, device: &Device, found: &mut Found) {
    for (name, value, limits) in [("w", device.w, limit.w), ("l", device.l, limit.l)] {
        let Some([least, most]) = limits else {
            continue;
        };
        if value < least || value > most {
            let what = format!("{name} is {value:e}, the limits are {least:e} and {most:e}");
            found.push(("size", what));
        }
    }
}

/// A device that conducts whatever the signals do carries current
/// between two supplies: one of its two nets is a supply, and the other
/// reaches another voltage through such devices. (`ends`: the voltages of
/// its two nets in stage 3.)
fn dc_path(ends: [Volts; 2]) -> Option<String> {
    let [a, b] = ends;
    let (supply, other) = [(a, b), (b, a)]
        .into_iter()
        .find(|(supply, other)| supply.set && other.range.with(supply.range) != supply.range)?;
    Some(format!(
        "always conducts, between a supply ({}) and a net that reaches {}",
        supply.range, other.range
    ))
}
