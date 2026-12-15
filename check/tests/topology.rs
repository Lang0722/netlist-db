//! The groups of a design, what each is, and the checks of their nets.
mod common;
use common::design;
use netlist_check::{
    checks::{Rules, given, run},
    design::Design,
    flow::solve,
    groups::{Role, gate_counts, groups},
    volts::Sources,
};

const MODELS: &str = ".global vdd\n.model nch nmos level=54\n.model pch pmos level=54\n";

const GATES: &str = "\
.subckt inv a y
mp y a vdd vdd pch
mn y a 0 0 nch
.ends
.subckt nand2 a b y
mp1 y a vdd vdd pch
mp2 y b vdd vdd pch
mn1 y a x 0 nch
mn2 x b 0 0 nch
.ends
.subckt nor3 a b c y
mp1 p1 a vdd vdd pch
mp2 p2 b p1 vdd pch
mp3 y c p2 vdd pch
mn1 y a 0 0 nch
mn2 y b 0 0 nch
mn3 y c 0 0 nch
.ends
";

/// The supply, and the nets `inputs` as signals.
fn rules(inputs: &[&str]) -> Rules {
    let signal = |name: &&str| format!(r#""{name}": [0, 1.8]"#);
    let signals: Vec<String> = inputs.iter().map(signal).collect();
    let json = format!(
        r#"{{"supplies": {{"vdd": 1.8}}, "signals": {{{}}}}}"#,
        signals.join(",")
    );
    serde_json::from_str(&json).unwrap()
}

/// The structures as `name count`.
fn census(design: &Design, rules: &Rules) -> Vec<String> {
    let report = run(design, rules);
    let line = |c: &netlist_check::checks::Census| format!("{} {}", c.structure, c.instances);
    report.structures.iter().map(line).collect()
}

/// The findings as `check path: what`.
fn found(design: &Design, rules: &Rules) -> Vec<String> {
    let report = run(design, rules);
    let line = |f: &netlist_check::checks::Finding| format!("{} {}: {}", f.check, f.path, f.what);
    report.findings.iter().map(line).collect()
}

#[test]
fn gates_are_named_from_their_logic() {
    // (the last one is `!(a b + c)`)
    let text = format!(
        "* gates\n{MODELS}{GATES}\
         .subckt aoi a b c y\nmp1 p a vdd vdd pch\nmp2 p b vdd vdd pch\nmp3 y c p vdd pch\n\
         mn1 y a n 0 nch\nmn2 n b 0 0 nch\nmn3 y c 0 0 nch\n.ends\n\
         x1 a b n1 nand2\nx2 n1 a b n2 nor3\nx3 n2 n3 inv\nx4 n3 a b n4 aoi\nx5 n4 n5 inv\nx6 n5 n6 inv\n.end\n"
    );
    let design = design("gates", &text);
    let rules = rules(&["a", "b"]);
    assert_eq!(
        census(&design, &rules),
        ["inverter 3", "nand2 1", "nor3 1", "static gate 1"]
    );
    assert_eq!(found(&design, &rules), [""; 0]);
}

#[test]
fn a_group_goes_up_to_where_its_nets_end() {
    // each device is in a wrapper subckt, as in a PDK
    let text = format!(
        "* wrappers\n{MODELS}\
         .subckt nmos_w d g s b\nm0 d g s b nch\n.ends\n\
         .subckt pmos_w d g s b\nm0 d g s b pch\n.ends\n\
         .subckt inv a y\nxp y a vdd vdd pmos_w\nxn y a 0 0 nmos_w\n.ends\n\
         .subckt buf a y\nx1 a m inv\nx2 m y inv\n.ends\n\
         x1 a n1 buf\nx2 n1 n2 buf\nx3 n2 n3 inv\n.end\n"
    );
    let design = design("wrappers", &text);
    let rules = rules(&["a"]);
    assert_eq!(census(&design, &rules), ["inverter 5"]);

    let given = given(&rules);
    let sources = solve(
        &design,
        &Sources {
            design: &design,
            given: &given,
        },
    );
    let groups = groups(&sources);
    // by cell: the groups that close in a state of it. The first inverter
    // of a `buf` closes there, on its net `m`; the second one at the top
    // level. (`buf` has two states: its input is a signal, or is not.)
    let mut closed: Vec<(&str, usize)> = sources
        .live()
        .map(|(at, state)| {
            (
                &*design.cell(state.node).name,
                groups.closed[at as usize].len(),
            )
        })
        .filter(|(_, groups)| *groups > 0)
        .collect();
    closed.sort_unstable();
    assert_eq!(closed, [("", 3), ("buf", 1), ("buf", 1)]);
    // the three at the top level are one body: the two devices of an `inv`
    let top = &groups.closed[sources.states.len() - 1];
    let body = &groups.bodies[top[0].body as usize];
    assert!(top.iter().all(|group| group.body == top[0].body));
    assert_eq!(body.devices.len(), 2);
    let roles: Vec<Role> = body.nets.iter().map(|(_, role)| *role).collect();
    assert_eq!(
        roles.iter().filter(|role| **role == Role::Channel).count(),
        1
    );
    assert_eq!(roles.iter().filter(|role| **role == Role::Input).count(), 1);
    // the calls that lead down to the body, and its output from the top
    assert_eq!(&*top[0].home, [0, 1]);
    assert_eq!(top[0].place(body, 0).path.len(), 0);
    assert_eq!(top[2].home.len(), 1);
}

#[test]
fn gates_are_counted_through_the_calls() {
    let text =
        format!("* loads\n{MODELS}{GATES}x1 a b n1 nand2\nx2 n1 n2 inv\nx3 n1 n3 inv\n.end\n");
    let design = design("loads", &text);
    let gates = gate_counts(&design);
    let top = design.cell(design.root);
    let of = |name| gates[design.root as usize][top.net_named(name).unwrap() as usize];
    assert_eq!([of("a"), of("n1"), of("n3")], [2, 4, 0]);
}

/// A latch (a transmission gate in, a tri-state inverter back), the same
/// with no way back, and its clock from a pin.
const LATCHES: &str = "\
.subckt latch d clk q
x1 clk clkb inv
x2 clkb clkd inv
x3 d db inv
mtn db clkd x 0 nch
mtp db clkb x vdd pch
x4 x q inv
mfp1 f1 q vdd vdd pch
mfp2 x clkd f1 vdd pch
mfn2 x clkb f2 0 nch
mfn1 f2 q 0 0 nch
.ends
.subckt dyn d clk q
x1 clk clkb inv
x3 d db inv
mtn db clk x 0 nch
mtp db clkb x vdd pch
x4 x q inv
.ends
";

#[test]
fn a_latch_is_static_once_its_clocks_are_known_as_opposite() {
    let text =
        format!("* latch\n{MODELS}{GATES}{LATCHES}x1 d clk q1 latch\nx2 q1 clk q2 latch\n.end\n");
    let design = design("latch", &text);
    let rules = rules(&["d", "clk"]);
    // in each latch: the two clock inverters; the inverter to `q`, which
    // drives the stage that drives it; the stage of the node `x`
    assert_eq!(
        census(&design, &rules),
        ["inverter 4", "inverter, in a loop 2", "static gate 2"]
    );
    assert_eq!(found(&design, &rules), [""; 0]);
}

#[test]
fn a_node_with_no_way_back_floats() {
    let text = format!("* dynamic\n{MODELS}{GATES}{LATCHES}x1 d clk q dyn\n.end\n");
    let design = design("dynamic", &text);
    let rules = rules(&["d", "clk"]);
    assert_eq!(census(&design, &rules), ["inverter 2", "tri-state 1"]);
    assert_eq!(
        found(&design, &rules),
        ["floating_node x1.x: nothing pulls it when x1.clk=0, x1.d=0"]
    );
}

#[test]
fn an_inverter_in_a_cell_below_ties_two_inputs() {
    // the transmission gate and the inverter of its clock are in `half`;
    // what drives the gate is above
    let text = format!(
        "* below\n{MODELS}{GATES}\
         .subckt half d clk x\nx1 clk clkb inv\nmtn d clk x 0 nch\nmtp d clkb x vdd pch\n.ends\n\
         x1 d0 db inv\nxh db clk x half\nx2 x q inv\n.end\n"
    );
    let design = design("below", &text);
    let rules = rules(&["d0", "clk"]);
    assert_eq!(census(&design, &rules), ["inverter 2", "tri-state 1"]);
    // (`xh.clkb` is no input of its own: it is the opposite of `clk`)
    assert_eq!(
        found(&design, &rules),
        ["floating_node x: nothing pulls it when d0=0, clk=0"]
    );
}

#[test]
fn an_n_pass_gate_gives_a_weak_high_and_a_resistor_load_contention() {
    let text = format!(
        "* weak\n{MODELS}{GATES}\
         x1 d db inv\nmt db en x 0 nch\nx2 x q inv\n\
         mp y 0 vdd vdd pch\nmn y a 0 0 nch\nx3 y z inv\n.end\n"
    );
    let design = design("weak", &text);
    let mut rules = rules(&["d", "en", "a"]);
    assert_eq!(
        census(&design, &rules),
        ["inverter 2", "tri-state 1", "ratioed 1"]
    );
    assert_eq!(
        found(&design, &rules),
        [
            "floating_node x: nothing pulls it when en=0, d=0",
            "weak_high x: only N devices pull it up when en=1, d=0",
            "contention y: both supplies pull it when a=1",
        ]
    );
    rules.skip = vec!["contention".to_owned(), "weak_high".to_owned()];
    assert_eq!(
        found(&design, &rules),
        ["floating_node x: nothing pulls it when en=0, d=0"]
    );
}

#[test]
fn the_cells_on_a_bit_line_are_one_group() {
    let text = format!(
        "* memory\n{MODELS}{GATES}\
         .subckt bit bl blb wl\nx1 q qb inv\nx2 qb q inv\n\
         ma1 bl wl q 0 nch\nma2 blb wl qb 0 nch\n.ends\n\
         .subckt column bl blb w0 w1 w2\nx0 bl blb w0 bit\nx1 bl blb w1 bit\nx2 bl blb w2 bit\n.ends\n\
         x0 bl0 blb0 w0 w1 w2 column\nx1 bl1 blb1 w0 w1 w2 column\n.end\n"
    );
    let design = design("memory", &text);
    let rules = rules(&["w0", "w1", "w2"]);
    // a bit line and a complement line of each column
    assert_eq!(census(&design, &rules), ["ratioed, in a loop 4"]);
    let given = given(&rules);
    let sources = solve(
        &design,
        &Sources {
            design: &design,
            given: &given,
        },
    );
    let groups = groups(&sources);
    // the two columns are one state, so one body for all the bit lines
    // and one for the others: 3 access devices and 3 inverters each
    let sizes: Vec<usize> = groups
        .bodies
        .iter()
        .map(|body| body.devices.len())
        .collect();
    assert_eq!(sizes.iter().filter(|&&size| size == 9).count(), 2);
    assert_eq!(*sizes.iter().max().unwrap(), 9);
}

#[test]
fn a_supply_with_no_voltage_joins_what_it_feeds() {
    // 120,000 devices on `vdd`, which no source and no rule sets
    let mut text = format!("* no supply\n{MODELS}{GATES}");
    for at in 0..60_000 {
        text.push_str(&format!("x{at} n{at} n{} inv\n", at + 1));
    }
    text.push_str(".end\n");
    let design = design("no_supply", &text);
    let rules: Rules = serde_json::from_str(r#"{"signals": {"n0": [0, 1.8]}}"#).unwrap();
    assert_eq!(census(&design, &rules), ["not read: too many devices 1"]);
}
