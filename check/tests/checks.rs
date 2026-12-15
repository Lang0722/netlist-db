//! The voltages of the nets, and what the checks find from them.
mod common;
use common::design;
use netlist_check::{
    checks::{Finding, Rules, given, run},
    design::Design,
    flow::solve,
    volts::{Channels, Range, Sources, microvolts},
};

const MODELS: &str = ".model nch nmos level=54\n.model pch pmos level=54\n";

/// An inverter between the ports `vdd` and `vss`.
const INV: &str = "\
.subckt inv a y vdd vss
mp y a vdd vdd pch w=2u l=0.1u
mn y a vss vss nch w=1u l=0.1u
.ends
";

fn rules(json: &str) -> Rules {
    serde_json::from_str(json).unwrap()
}

/// The findings as `check path copies`.
fn found(design: &Design, rules: &Rules) -> Vec<String> {
    let line = |f: &Finding| format!("{} {} {}", f.check, f.path, f.copies);
    run(design, rules).findings.iter().map(line).collect()
}

/// What the nets `nets` of the top level can reach (stage 2).
fn reach(design: &Design, rules: &Rules, nets: &[&str]) -> Vec<String> {
    let given = given(rules);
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
    let (top, values) = (
        design.cell(design.root),
        &reach.states.last().unwrap().values,
    );
    let of = |name: &&str| {
        values[top.net_named(name).unwrap() as usize]
            .range
            .to_string()
    };
    nets.iter().map(of).collect()
}

#[test]
fn a_range_is_a_point_or_two_ends() {
    assert_eq!(
        Range::new(microvolts(1.8), microvolts(0.0)).to_string(),
        "0 V to 1.8 V"
    );
    assert_eq!(Range::point(microvolts(-0.5)).to_string(), "-0.5 V");
    assert_eq!(Range::NONE.to_string(), "no voltage");
    assert!(Range::point(3).is_point() && !Range::NONE.is_point());
    assert_eq!(Range::NONE.with(Range::point(3)), Range::point(3));
}

#[test]
fn a_clean_chain_has_no_finding() {
    let text = format!(
        "* chain\n{MODELS}{INV}\
         .subckt buf a y vdd vss\nx1 a m vdd vss inv\nx2 m y vdd vss inv\n.ends\n\
         vdd vdd 0 1.8\nvin in 0 pulse(0 1.8 0 1n)\n\
         x1 in n1 vdd 0 buf\nx2 n1 n2 vdd 0 buf\nx3 n2 out vdd 0 buf\n.end\n"
    );
    let design = design("clean", &text);
    let rules = rules(r#"{"signals": {"in": [0, 1.8]}}"#);
    assert_eq!(found(&design, &rules), [""; 0]);
    // a supply keeps its voltage, whatever it feeds
    assert_eq!(
        reach(&design, &rules, &["vdd", "in", "n1", "out"]),
        ["1.8 V", "0 V to 1.8 V", "0 V to 1.8 V", "0 V to 1.8 V"]
    );
}

#[test]
fn a_gate_that_nothing_drives_floats() {
    let text = format!(
        "* floating\n{MODELS}{INV}\
         vdd vdd 0 1.8\nx1 nc y vdd 0 inv\nx2 y z vdd 0 inv\nc1 nc y 1f\n.end\n"
    );
    let design = design("floating", &text);
    // (`y` is driven: the inverter with the floating gate still drives it)
    assert_eq!(
        found(&design, &Rules::default()),
        ["floating_gate x1.mp 1", "floating_gate x1.mn 1"]
    );
}

#[test]
fn a_cell_in_two_supplies_is_two_states() {
    // a regulator in a subckt makes the 3.3 V supply
    let text = format!(
        "* domains\n{MODELS}{INV}\
         .subckt reg out\nv1 out mid 1.5\nv2 mid 0 1.8\n.ends\n\
         vdd vdd 0 1.8\nxreg vddh reg\n\
         x1 in a vdd 0 inv\nx2 in b vdd 0 inv\nx3 in c vdd 0 inv\n\
         x4 a d vddh 0 inv\nx5 b e vddh 0 inv\n.end\n"
    );
    let design = design("domains", &text);
    assert_eq!(design.cells.len(), 3);
    let rules = rules(
        r#"{"signals": {"in": [0, 1.8]},
            "limits": [{"model": "?ch", "vgs": 2.0}, {"model": "*ch", "vgs": 2.0, "vds": 2.0}]}"#,
    );
    assert_eq!(
        reach(&design, &rules, &["vddh", "d"]),
        ["3.3 V", "0 V to 3.3 V"]
    );
    // (`?` is no wildcard: only the second limit names a model)
    assert_eq!(
        found(&design, &rules),
        [
            "over_voltage x4.mp 2",
            "over_voltage x4.mp 2",
            "over_voltage x4.mn 2",
        ]
    );
    let report = run(&design, &rules);
    let whats: Vec<&str> = report.findings.iter().map(|f| &*f.what).collect();
    assert_eq!(
        whats,
        [
            "vgs can be 3.3 V, the limit is 2 V",
            "vds can be 3.3 V, the limit is 2 V",
            "vds can be 3.3 V, the limit is 2 V",
        ]
    );
    assert_eq!(report.findings[0].cell, "inv");
}

#[test]
fn a_bulk_above_the_channel_of_an_n_device_is_forward() {
    let text = format!(
        "* bulk\n{MODELS}\
         vdd vdd 0 1.8\nvlo vlo 0 1.2\n\
         mn1 y in 0 vdd nch w=1u l=0.1u\n\
         mp1 y in vdd vlo pch w=1u l=0.1u\n\
         mn2 y in 0 0 nch w=1u l=0.1u\n\
         mp2 y in vdd vdd pch w=1u l=0.1u\n.end\n"
    );
    let design = design("bulk", &text);
    let rules = rules(r#"{"signals": {"in": [0, 1.8]}}"#);
    let report = run(&design, &rules);
    let lines: Vec<String> = report
        .findings
        .iter()
        .map(|f| format!("{}: {}", f.path, f.what))
        .collect();
    assert_eq!(
        lines,
        [
            "mn1: the bulk (1.8 V) can be 1.8 V forward of the channel (0 V to 1.8 V)",
            "mp1: the bulk (1.2 V) can be 0.6 V forward of the channel (0 V to 1.8 V)",
        ]
    );
}

#[test]
fn devices_that_always_conduct_between_two_supplies_are_a_dc_path() {
    let text = format!(
        "* dc path\n{MODELS}{INV}\
         vdd vdd 0 1.8\n\
         * a resistor, and an N device with its gate on the supply\n\
         r1 vdd mid 1k\nmhold mid vdd low 0 nch w=1u l=0.1u\nvmeas low 0 0\n\
         * an inverter, a pull-up of an input, a divider with a P device that is off\n\
         x1 in y vdd 0 inv\nr2 vdd in 10k\n\
         r3 vdd top 1k\nmoff top vdd 0 vdd pch w=1u l=0.1u\n.end\n"
    );
    let design = design("dc_path", &text);
    let rules = rules(r#"{"signals": {"in": [0, 1.8]}}"#);
    let report = run(&design, &rules);
    let lines: Vec<String> = report
        .findings
        .iter()
        .map(|f| format!("{}: {}", f.path, f.what))
        .collect();
    assert_eq!(
        lines,
        [
            "r1: always conducts, between a supply (1.8 V) and a net that reaches 0 V to 1.8 V",
            "mhold: always conducts, between a supply (0 V) and a net that reaches 0 V to 1.8 V",
        ]
    );
}

#[test]
fn a_dc_path_through_two_cells_is_found_in_each() {
    // half of the path is in each subckt, the supplies come in on ports
    let text = "* two halves\n.global vdd\n\
        .subckt up a\nr1 vdd a 1k\n.ends\n\
        .subckt down a\nr1 a 0 1k\n.ends\n\
        vdd vdd 0 1.8\n\
        x1 n1 up\nx2 n1 down\nx3 n2 up\nx4 n2 down\nx5 n3 up\n.end\n";
    let design = design("two_halves", text);
    assert_eq!(
        found(&design, &Rules::default()),
        ["dc_path x1.r1 2", "dc_path x2.r1 2"]
    );
}

#[test]
fn sizes_have_limits_by_model() {
    let text = format!(
        "* sizes\n.global vdd\n{MODELS}\
         .subckt cell a y w=1u l=0.1u\nmn y a 0 0 nch w=w l=l\nmp y a vdd vdd pch w=w l=l\n.ends\n\
         vdd vdd 0 1.8\n\
         x1 in a cell\nx2 in b cell\nx3 in c cell l=0.05u\nx4 in d cell w=30u\n.end\n"
    );
    let design = design("sizes", &text);
    let rules = rules(
        r#"{"signals": {"in": [0, 1.8]},
            "limits": [{"model": "n*", "l": [0.08e-6, 1e-6], "w": [0.2e-6, 20e-6]}]}"#,
    );
    let report = run(&design, &rules);
    let lines: Vec<String> = report
        .findings
        .iter()
        .map(|f| format!("{}: {}", f.path, f.what))
        .collect();
    assert_eq!(
        lines,
        [
            "x3.mn: l is 5e-8, the limits are 8e-8 and 1e-6",
            "x4.mn: w is 3e-5, the limits are 2e-7 and 2e-5",
        ]
    );
}

#[test]
fn a_range_passes_through_the_devices_of_a_cell_below() {
    // the only way from `a` to `b` is the resistor in the subckt
    let text = format!(
        "* through\n{MODELS}\
         .subckt wire a b\nr1 a m 1k\nl1 m b 1n\n.ends\n\
         vdd vdd 0 1.8\nx1 vdd n1 wire\nx2 n1 n2 wire\n\
         mn y n2 0 0 nch w=1u l=0.1u\nr1 vdd y 10k\n.end\n"
    );
    let design = design("through", &text);
    let rules = Rules::default();
    assert_eq!(
        reach(&design, &rules, &["n1", "n2", "y"]),
        ["1.8 V", "1.8 V", "0 V to 1.8 V"]
    );
    // the gate is held on through the two cells: the pull-up conducts
    assert_eq!(found(&design, &rules), ["dc_path mn 1", "dc_path r1 1"]);
}

#[test]
fn a_global_supply_reaches_cells_with_no_port_for_it() {
    let text = format!(
        "* global\n.global vdd vbb\n{MODELS}\
         .subckt inv a y\nmp y a vdd vdd pch w=2u l=0.1u\nmn y a 0 vbb nch w=1u l=0.1u\n.ends\n\
         .subckt buf a y\nx1 a m inv\nx2 m y inv\n.ends\n\
         x1 in out buf\n.end\n"
    );
    let design = design("global", &text);
    // the supplies are in the rules only, by name
    let supplies = rules(r#"{"supplies": {"VDD": 1.8, "vbb": -0.5}, "signals": {"in": [0, 1.8]}}"#);
    assert_eq!(found(&design, &supplies), [""; 0]);
    assert_eq!(reach(&design, &supplies, &["out"]), ["0 V to 1.8 V"]);
    // with no voltage for them, ground is all that a net reaches
    let no_supplies = rules(r#"{"signals": {"in": [0, 1.8]}}"#);
    assert_eq!(reach(&design, &no_supplies, &["out"]), ["0 V"]);
}

#[test]
fn rules_reject_a_name_that_is_not_one() {
    let error = serde_json::from_str::<Rules>(r#"{"supply": {"vdd": 1.8}}"#).unwrap_err();
    assert!(
        error.to_string().contains("unknown field `supply`"),
        "{error}"
    );
    assert_eq!(Rules::default().vth, 0.3);
}
