//! DSPF files: the included form and `.option sim_dspf`.

mod common;
use common::{Deck, all_page, close_rel, expected, load, owned, pins, repo, write_deck};

use netlist_query::{Diagnostic, NetInfo, NetView, Netlist, Page, Parasitics, TraceDir};

fn info(net: &Netlist, scope: &str, name: &str, view: NetView) -> NetInfo {
    net.net_info(scope, name, view, &all_page())
        .unwrap_or_else(|e| panic!("net_info({scope:?}, {name:?}): {e}"))
}

fn diags(net: &Netlist) -> Vec<Diagnostic> {
    net.diagnostics(None, &all_page()).unwrap().items
}

/// The `extra.nets` of a golden case.
fn golden_nets(case: &str) -> serde_json::Value {
    expected(case)["extra"]["nets"].clone()
}

/// `p` matches the golden numbers of one net.
fn check_sums(p: &Parasitics, want: &serde_json::Value) {
    assert!(
        close_rel(
            p.total_cap.unwrap(),
            want["total_cap"].as_f64().unwrap(),
            1e-9
        ),
        "{p:?}"
    );
    assert_eq!(p.r_count, want["r_count"].as_u64().unwrap(), "{p:?}");
    assert!(
        close_rel(p.r_sum.unwrap(), want["r_sum"].as_f64().unwrap(), 1e-9),
        "{p:?}"
    );
    assert_eq!(p.c_count, want["c_count"].as_u64().unwrap(), "{p:?}");
    assert!(
        close_rel(p.c_sum.unwrap(), want["c_sum"].as_f64().unwrap(), 1e-9),
        "{p:?}"
    );
    assert_eq!(p.pins as u64, want["pins"].as_u64().unwrap(), "{p:?}");
}

/// The DSPF of the golden cases, as a file of its own.
fn inv_dspf() -> String {
    std::fs::read_to_string(repo("golden/cases/dspf_backannot/inv.dspf")).unwrap()
}

#[test]
fn dspf_logical_net() {
    // golden `dspf_included`: the DSPF is the netlist itself
    let net = load(repo("golden/cases/dspf_included/deck.sp"));
    let a = info(&net, "xi", "A", NetView::Logical);
    // `MN1 MN1:D MN1:G …`: the gate is on `MN1:G`, a pin node of net `A`
    assert_eq!(pins(&a), owned(&[("mn1", "g"), ("mp1", "g")]));
    assert!(a.is_port);
    assert_eq!(a.total, 2);
    assert!(a.connections.items.iter().all(|c| c.node.is_none()));
    let y = info(&net, "xi", "y", NetView::Logical);
    assert_eq!(pins(&y), owned(&[("mn1", "d"), ("mp1", "d")]));
    // a sub-node or a pin node answers for its net
    for node in ["A:1", "mn1:g", "MP1:G"] {
        let n = info(&net, "xi", node, NetView::Logical);
        assert_eq!(n.net, "A", "{node}");
        assert_eq!(pins(&n), pins(&a), "{node}");
        assert!(
            n.caveats.iter().any(|c| c.contains("DSPF")),
            "{:?}",
            n.caveats
        );
    }
    // the parasitic capacitors are not pins of `VSS` in the logical view
    let vss = info(&net, "xi", "vss", NetView::Logical);
    assert_eq!(pins(&vss), owned(&[("mn1", "s"), ("mn1", "b")]));
    // the top level does not change
    let top = info(&net, "", "in", NetView::Logical);
    assert_eq!(pins(&top), owned(&[("xi", "A"), ("vin", "1")]));
    assert!(top.parasitics.is_none());
}

#[test]
fn dspf_parasitic_sums() {
    let net = load(repo("golden/cases/dspf_included/deck.sp"));
    let want = golden_nets("dspf_included");
    for (name, key) in [("A", "a"), ("Y", "y")] {
        let i = info(&net, "xi", name, NetView::Logical);
        check_sums(i.parasitics.as_ref().expect("parasitics"), &want[key]);
    }
    // a net with no `*|NET` block has none
    assert!(
        info(&net, "xi", "vdd", NetView::Logical)
            .parasitics
            .is_none()
    );
}

#[test]
fn dspf_not_in_device_totals() {
    let path = repo("golden/cases/dspf_included/expected.json");
    let golden: serde_json::Value =
        serde_json::from_str(&std::fs::read_to_string(path).unwrap()).unwrap();
    let net = load(repo("golden/cases/dspf_included/deck.sp"));
    let s = net.summary();
    let devs = s.expanded_devices.clone().unwrap();
    let parasitic_r = golden["extra"]["parasitic_resistors"].as_u64().unwrap();
    let parasitic_c = golden["extra"]["parasitic_capacitors"].as_u64().unwrap();
    assert_eq!(
        devs.get("resistor").copied(),
        Some(golden["totals"]["resistors"].as_u64().unwrap() - parasitic_r)
    );
    assert_eq!(devs.get("capacitor"), None);
    assert_eq!(devs.get("mosfet").copied(), Some(2));
    let par = s.expanded_parasitics.clone().unwrap();
    assert_eq!(par.get("resistor").copied(), Some(parasitic_r));
    assert_eq!(par.get("capacitor").copied(), Some(parasitic_c));
    assert_eq!(s.dspf.len(), 1);
    let f = &s.dspf[0];
    assert_eq!(
        (f.mode.as_str(), f.subckt.as_deref()),
        ("included", Some("inv"))
    );
    assert_eq!((f.nets, f.resistors, f.capacitors), (2, 5, 3));
    // the subckt lists its devices without the parasitics
    let inv = net.subckt_info("inv", &all_page()).unwrap();
    let types: Vec<(&str, usize)> = inv
        .devices_by_type
        .iter()
        .map(|g| (g.r#type.as_str(), g.count))
        .collect();
    assert_eq!(types, [("mosfet", 2)]);
    let p = inv.parasitics.unwrap();
    assert_eq!((p.nets, p.resistors, p.capacitors), (2, 5, 3));
    assert_eq!(inv.elements.total, 2);
    let rows = net
        .list_subckts(None, Default::default(), &all_page())
        .unwrap();
    assert_eq!(rows.items[0].devices, 2);
}

#[test]
fn dspf_through_include() {
    let deck = write_deck(
        "include",
        &[
            (
                "main.sp",
                "* t\n.include 'inv.dspf'\n.model nch nmos level=1\n.model pch pmos level=1\nxi in out vdd 0 inv\nvdd vdd 0 1\nvin in 0 0.5\n.end\n",
            ),
            ("inv.dspf", &inv_dspf()),
        ],
    );
    let net = load(&deck.main);
    let want = golden_nets("dspf_included");
    let a = info(&net, "xi", "a", NetView::Logical);
    assert_eq!(pins(&a), owned(&[("mn1", "g"), ("mp1", "g")]));
    check_sums(a.parasitics.as_ref().unwrap(), &want["a"]);
    assert_eq!(
        net.summary().expanded_devices.unwrap().get("resistor"),
        None
    );
}

#[test]
fn dspf_header_after_first_line() {
    // a `*|DSPF` line after line 1 still makes the file a DSPF
    let dspf = format!("* extracted\n{}", inv_dspf());
    let deck = write_deck(
        "header_line2",
        &[
            (
                "main.sp",
                "* t\n.include 'inv.dspf'\n.model nch nmos level=1\n.model pch pmos level=1\nxi in out vdd 0 inv\nvdd vdd 0 1\nvin in 0 0.5\n.end\n",
            ),
            ("inv.dspf", &dspf),
        ],
    );
    assert_eq!(load(&deck.main).summary().dspf.len(), 1);
}

#[test]
fn dspf_backannot() {
    // golden `dspf_backannot`: `.option sim_dspf="inv inv.dspf"`
    let net = load(repo("golden/cases/dspf_backannot/deck.sp"));
    let want = golden_nets("dspf_included");
    let a = info(&net, "xi", "A", NetView::Logical);
    assert_eq!(pins(&a), owned(&[("mn1", "g"), ("mp1", "g")]));
    check_sums(a.parasitics.as_ref().expect("parasitics"), &want["a"]);
    check_sums(
        info(&net, "xi", "y", NetView::Logical)
            .parasitics
            .as_ref()
            .unwrap(),
        &want["y"],
    );
    assert!(info(&net, "", "in", NetView::Logical).parasitics.is_none());
    let s = net.summary();
    assert_eq!(s.dspf.len(), 1);
    let f = &s.dspf[0];
    assert_eq!(
        (f.mode.as_str(), f.scope.as_deref()),
        ("sim_dspf", Some("inv"))
    );
    assert_eq!(
        (f.nets, f.resistors, f.capacitors, f.unmatched_nets),
        (2, 5, 3, 0)
    );
    // the DSPF devices are not devices of the netlist
    let devs = s.expanded_devices.unwrap();
    assert_eq!(devs.get("resistor").copied(), Some(2));
    assert_eq!(devs.get("capacitor"), None);
    assert!(s.expanded_parasitics.is_none());
    assert!(
        diags(&net).iter().all(|d| !d.code.starts_with("dspf")),
        "{:?}",
        diags(&net)
    );
}

const PRE: &str = "* pre-layout\n{option}\n.model nch nmos level=1\n.model pch pmos level=1\n\
.subckt inv A Y VDD VSS\nMN1 Y A VSS VSS nch W=1u L=0.1u\nMP1 Y A VDD VDD pch W=2u L=0.1u\n.ends\n\
xi in out vdd 0 inv\nxj out o2 vdd 0 inv\nvdd vdd 0 1\nvin in 0 0.5\n.end\n";

fn backannot(name: &str, option: &str) -> (Deck, Netlist) {
    let main = PRE.replace("{option}", option);
    let deck = write_deck(name, &[("main.sp", &main), ("inv.dspf", &inv_dspf())]);
    let net = load(&deck.main);
    (deck, net)
}

#[test]
fn dspf_backannot_scopes() {
    // a subckt name: every instance of it
    let (_d, net) = backannot("by_subckt", ".option sim_dspf=\"inv inv.dspf\"");
    assert!(info(&net, "xj", "a", NetView::Logical).parasitics.is_some());
    // without `.option sim_dspf_rail=on`, a caveat (golden
    // `dspf_backannot`); with it, none
    let rail = |net: &Netlist| {
        let p = info(net, "xj", "a", NetView::Logical).parasitics.unwrap();
        p.caveats.iter().any(|c| c.contains("sim_dspf_rail"))
    };
    assert!(rail(&net));
    let (_d, net) = backannot(
        "by_subckt_rail",
        ".option sim_dspf=\"inv inv.dspf\" sim_dspf_rail=on",
    );
    assert!(!rail(&net));
    // an instance name: that instance only
    let (_d, net) = backannot("by_instance", ".option sim_dspf=\"XI inv.dspf\"");
    assert!(info(&net, "xi", "a", NetView::Logical).parasitics.is_some());
    assert!(info(&net, "xj", "a", NetView::Logical).parasitics.is_none());
    assert_eq!(net.summary().dspf[0].subckt.as_deref(), Some("inv"));
    // no scope: the top level, which has no net `A` or `Y`
    let (_d, net) = backannot("no_scope", ".option sim_dspf=\"inv.dspf\"");
    assert!(info(&net, "xi", "a", NetView::Logical).parasitics.is_none());
    assert_eq!(net.summary().dspf[0].unmatched_nets, 2);
    assert!(diags(&net).iter().any(|d| d.code == "dspf_net_unmatched"));
    // a scope that names nothing (HSPICE: "Wrong instance or subckt name")
    let (_d, net) = backannot("bad_scope", ".option sim_dspf=\"@inv inv.dspf\"");
    assert!(
        diags(&net).iter().any(|d| d.code == "dspf_scope_unknown"),
        "{:?}",
        diags(&net)
    );
    // a file that is not there
    let (_d, net) = backannot("missing", ".option sim_dspf=\"inv nosuch.dspf\"");
    assert!(
        diags(&net).iter().any(|d| d.code == "dspf_file_missing"),
        "{:?}",
        diags(&net)
    );
    assert!(net.summary().dspf.is_empty());
}

#[test]
fn dspf_physical_view_pages() {
    let net = load(repo("golden/cases/dspf_included/deck.sp"));
    let p1 = net
        .net_info(
            "xi",
            "A",
            NetView::Physical,
            &Page {
                limit: 4,
                cursor: None,
            },
        )
        .unwrap();
    // R1 R2 R3 C1 C2 and the gates, on `A`, `A:1`, `MN1:G`, `MP1:G`
    assert_eq!(p1.total, 10);
    assert_eq!(p1.connections.next_cursor.as_deref(), Some("4"));
    let got: Vec<(String, String, String)> = p1
        .connections
        .items
        .iter()
        .map(|c| {
            (
                c.element.to_ascii_lowercase(),
                c.pin_role.clone(),
                c.node.clone().unwrap(),
            )
        })
        .collect();
    let s = |a: &str, b: &str, c: &str| (a.to_owned(), b.to_owned(), c.to_owned());
    assert_eq!(
        got,
        [
            s("r1", "1", "A"),
            s("r1", "2", "A:1"),
            s("r2", "1", "A:1"),
            s("r2", "2", "MN1:G")
        ]
    );
    let rest = net
        .net_info(
            "xi",
            "A",
            NetView::Physical,
            &Page {
                limit: 50,
                cursor: p1.connections.next_cursor.clone(),
            },
        )
        .unwrap();
    let last: Vec<(String, String)> = rest
        .connections
        .items
        .iter()
        .map(|c| (c.element.to_ascii_lowercase(), c.node.clone().unwrap()))
        .collect();
    assert_eq!(
        last,
        owned(&[
            ("r3", "A:1"),
            ("r3", "MP1:G"),
            ("c1", "A:1"),
            ("c2", "MN1:G"),
            ("mn1", "MN1:G"),
            ("mp1", "MP1:G")
        ])
    );
    // a sub-node: its own pins only
    let sub = info(&net, "xi", "a:1", NetView::Physical);
    assert_eq!(
        pins(&sub),
        owned(&[("r1", "2"), ("r2", "1"), ("r3", "1"), ("c1", "1")])
    );
    // no DSPF: the node is the net
    let top = info(&net, "", "in", NetView::Physical);
    assert!(
        top.connections
            .items
            .iter()
            .all(|c| c.node.as_deref() == Some("in"))
    );
}

#[test]
fn dspf_trace_uses_logical_nets() {
    let net = load(repo("golden/cases/dspf_included/deck.sp"));
    let up = net
        .trace_net("xi", "MN1:G", TraceDir::Up, 2, &all_page())
        .unwrap();
    let to: Vec<(String, String)> = up
        .hops
        .items
        .iter()
        .map(|h| (h.from_net.clone(), h.to_net.clone()))
        .collect();
    assert_eq!(to, owned(&[("A", "in")]));
    let down = net
        .trace_net("", "out", TraceDir::Down, 2, &all_page())
        .unwrap();
    assert_eq!(down.hops.items[0].to_net, "Y");
}

#[test]
fn dspf_header_and_blocks() {
    // `<>` bus bits, a `*|NET` cap with a unit, `*+` continuation, an
    // instance section after the blocks, and a resistor value as `r=`
    let dspf = "*|DSPF 1.0\n*|DIVIDER /\n*|DELIMITER :\n*|BUSBIT <>\n*|GROUND_NET 0\n\
.SUBCKT blk D<0> Q\n\
*|NET D<0> 0.02PF\n*|P (D<0> I 0 0 0)\n*|I (X1:A X1 A I 1e-16 0 0)\n*+ \n*|S (D<0>:1 0 0)\n\
R1 D<0> D<0>:1 r=4\nR2 D<0>:1 X1:A 6\nC1 D<0>:1 0 1f\n\
*|NET Q 0.01PF\n*|P (Q O 0 0 0)\n*|I (X1:Z X1 Z O 0 0 0)\nR3 X1:Z Q 2\n\
X1 X1:A X1:Z buf\n.ENDS\n";
    let main = "* t\n.subckt buf a z\nrb a z 1k\n.ends\n.include 'blk.dspf'\nx0 n1 n2 blk\nv1 n1 0 1\n.end\n";
    let deck = write_deck("header", &[("main.sp", main), ("blk.dspf", dspf)]);
    let net = load(&deck.main);
    let d = info(&net, "x0", "d<0>", NetView::Logical);
    assert_eq!(pins(&d), owned(&[("x1", "a")]));
    let p = d.parasitics.unwrap();
    assert!(close_rel(p.total_cap.unwrap(), 0.02e-12, 1e-9), "{p:?}");
    assert_eq!((p.r_count, p.c_count, p.pins), (2, 1, 2));
    assert!(
        close_rel(p.r_sum.unwrap(), 10.0, 1e-9) && close_rel(p.c_sum.unwrap(), 1e-15, 1e-9),
        "{p:?}"
    );
    // the `X` line of the instance section is a device of the subckt
    let t = net
        .trace_net("", "n1", TraceDir::Down, 3, &all_page())
        .unwrap();
    let to: Vec<(String, String)> = t
        .hops
        .items
        .iter()
        .map(|h| (h.to_scope.clone(), h.to_net.clone()))
        .collect();
    assert_eq!(to, owned(&[("x0", "D<0>"), ("x0.x1", "a")]));
    let devs = net.summary().expanded_devices.unwrap();
    assert_eq!(devs.get("resistor").copied(), Some(1));
}

#[test]
fn dspf_net_named_only_in_its_block() {
    // an internal net: no node is named `mid`, only `mid:1`, `mid:2` and
    // pin nodes
    let dspf = "*|DSPF 1.0\n.SUBCKT two A Y VSS\n\
*|NET mid 3e-15\n*|I (M1:D M1 D B 0 0 0)\n*|I (M2:G M2 G I 0 0 0)\n*|S (mid:1 0 0)\n*|S (mid:2 0 0)\n\
R1 M1:D mid:1 1\nR2 mid:1 mid:2 2\nR3 mid:2 M2:G 3\nC1 mid:1 VSS 1f\n\
M1 M1:D A VSS VSS n\nM2 Y M2:G VSS VSS n\n.ENDS\n";
    let main = "* t\n.model n nmos level=1\n.include 'two.dspf'\nx1 a y 0 two\nv1 a 0 1\n.end\n";
    let deck = write_deck("name_only", &[("main.sp", main), ("two.dspf", dspf)]);
    let net = load(&deck.main);
    let mid = info(&net, "x1", "mid", NetView::Logical);
    assert_eq!(mid.net, "mid");
    assert_eq!(pins(&mid), owned(&[("m1", "d"), ("m2", "g")]));
    let p = mid.parasitics.unwrap();
    assert_eq!((p.r_count, p.c_count, p.pins), (3, 1, 2));
    assert!(close_rel(p.r_sum.unwrap(), 6.0, 1e-9), "{p:?}");
    // a sub-node answers for `mid`, with its parasitics
    let sub = info(&net, "x1", "MID:2", NetView::Logical);
    assert_eq!(sub.net, "mid");
    assert!(sub.parasitics.is_some());
    // the physical view of the net: every node of the block
    assert_eq!(info(&net, "x1", "mid", NetView::Physical).total, 9);
}

/// The ports of the first definition of a DSPF are nets of the file also
/// when they go on on a `+` line, and when the definition is a `.MACRO`:
/// a resistor to such a port is a device, not a parasitic of the block.
#[test]
fn dspf_ports_of_the_first_definition() {
    for (name, head, end) in [
        ("ports_plus", ".SUBCKT blk A\n+ B", ".ENDS"),
        ("ports_macro", ".MACRO blk A B", ".EOM"),
    ] {
        let dspf = format!(
            "*|DSPF 1.0\n{head}\n*|NET A 1e-15\n*|P (A I 0 0 0)\nR1 A A:1 10\nRX A:1 B 5\nC1 A:1 0 1f\n{end}\n"
        );
        let main = "* t\n.include 'blk.dspf'\nxi in out blk\nv1 in 0 1\n.end\n";
        let d = write_deck(name, &[("main.sp", main), ("blk.dspf", &dspf)]);
        let net = load(&d.main);
        let p = info(&net, "xi", "a", NetView::Logical).parasitics.unwrap();
        assert_eq!((p.r_count, p.c_count), (1, 1), "{name}: {p:?}");
        assert!(
            diags(&net).iter().any(|d| d.code == "dspf_device_in_block"),
            "{name}"
        );
    }
}

#[test]
fn dspf_ground_block() {
    // a hierarchical DSPF with a block named `gnd` (review: a trace up
    // from it panicked, and `gnd` and its sub-nodes gave other pins)
    let d = write_deck(
        "ground_block",
        &[
            (
                "hgnd.sp",
                r#"* t
.subckt buf in vss
r9 in vss 1k
.ends
.include 'hgnd.dspf'
x0 a 0 top
va a 0 1
.end
"#,
            ),
            (
                "hgnd.dspf",
                r#"*|DSPF 1.0
*|DIVIDER /
*|DELIMITER :
.SUBCKT top A gnd
*|NET A 1e-15
*|P (A I 0 0 0)
*|I (X1:IN X1 IN I 0 0 0)
R1 A X1:IN 10
*|NET gnd 2e-15
*|P (gnd B 0 0 0)
*|I (X1:VSS X1 VSS B 0 0 0)
R2 gnd X1:VSS 0.5
* Instance Section
X1 X1:IN X1:VSS buf
.ENDS
"#,
            ),
        ],
    );
    let net = load(&d.main);
    let up = net
        .trace_net("x0.x1", "vss", TraceDir::Up, 3, &all_page())
        .unwrap();
    let hops: Vec<_> = up
        .hops
        .items
        .iter()
        .map(|h| (h.to_scope.as_str(), h.to_net.as_str()))
        .collect();
    assert_eq!(hops, [("x0", "0")]);
    let a = info(&net, "x0", "gnd", NetView::Logical);
    let b = info(&net, "x0", "X1:VSS", NetView::Logical);
    assert!(a.is_ground && b.is_ground);
    assert_eq!(pins(&a), pins(&b));
    assert_eq!(pins(&a), owned(&[("x1", "vss")]));
    // a flat DSPF as the deck: the block and its sub-node are one net
    let d = write_deck(
        "ground_flat",
        &[(
            "flat.sp",
            r#"*|DSPF 1.0
*|DIVIDER /
*|DELIMITER :
*|NET in 1e-15
*|P (in I 0 0 0)
*|I (M1:G M1 G I 1e-16 0 0)
R1 in M1:G 10
C1 M1:G gnd:1 1e-16
*|NET gnd 5e-15
*|P (gnd B 0 0 0)
*|I (M1:S M1 S B 0 0 0)
*|S (gnd:1 0 0)
R2 gnd gnd:1 1
R3 gnd:1 M1:S 2
*|NET out 1e-15
*|I (M1:D M1 D B 0 0 0)
R4 M1:D out 3
* Instance Section
M1 M1:D M1:G M1:S M1:S nch W=1u L=0.1u
.model nch nmos level=1
vin in 0 1
rl out vdd 1k
vdd vdd 0 1
.end
"#,
        )],
    );
    let net = load(&d.main);
    let a = info(&net, "", "gnd", NetView::Logical);
    assert_eq!(pins(&a), pins(&info(&net, "", "gnd:1", NetView::Logical)));
    assert_eq!(a.total, 4, "{:?}", pins(&a));
}

#[test]
fn dspf_instance_section_devices() {
    // R and C devices at the start of the instance section are devices,
    // and do not join `VDD` and `OUT`
    let text = r#"*|DSPF 1.0
*|DIVIDER /
*|DELIMITER :
.SUBCKT amp IN OUT VDD VSS
*|NET IN 1e-15
*|P (IN I 0 0 0)
*|I (M1:G M1 G I 1e-16 0 0)
R1 IN M1:G 10
C1 M1:G VSS 1e-16
*|NET OUT 2e-15
*|P (OUT O 0 0 0)
*|I (M1:D M1 D B 0 0 0)
R2 M1:D OUT 20
C2 OUT VSS 5e-16
*
* Instance Section
*
CMIM0 OUT VSS 1p
RPOLY0 VDD M1:D 10k
M1 M1:D M1:G VSS VSS nch W=1u L=0.1u
.ENDS
"#;
    for (name, dspf) in [
        ("marked", text.to_owned()),
        ("unmarked", text.replace("* Instance Section\n", "")),
    ] {
        let d = write_deck(
            name,
            &[
                (
                    "inst_rc.sp",
                    r#"* t
.include 'inst_rc.dspf'
.model nch nmos level=1
xa in out vdd 0 amp
vdd vdd 0 1
vin in 0 0.5
.end
"#,
                ),
                ("inst_rc.dspf", &dspf),
            ],
        );
        let net = load(&d.main);
        let s = net.summary();
        let devs = s.expanded_devices.as_ref().unwrap();
        assert_eq!(
            (devs["resistor"], devs["mosfet"]),
            (1, 1),
            "{name}: {devs:?}"
        );
        let vdd = info(&net, "xa", "vdd", NetView::Logical);
        assert_eq!(vdd.net.to_ascii_lowercase(), "vdd", "{name}");
        assert_eq!(pins(&vdd), owned(&[("rpoly0", "1")]), "{name}");
        let out = info(&net, "xa", "out", NetView::Logical);
        let p = out.parasitics.as_ref().unwrap();
        assert_eq!((p.r_count, p.r_sum), (1, Some(20.0)), "{name}");
        let warned = diags(&net).iter().any(|d| d.code == "dspf_device_in_block");
        // without the marker line, `CMIM0` (it touches `OUT`) is read as a
        // parasitic of `OUT`, and `RPOLY0` (it touches `VDD`) as a device
        assert_eq!(warned, name == "unmarked", "{name}");
    }
}

#[test]
fn dspf_unread_values() {
    let d = write_deck(
        "unread",
        &[
            (
                "main.sp",
                "* t\n.param rpar=3\n.include 'blk.dspf'\nxi in out blk\nv1 in 0 1\n.end\n",
            ),
            (
                "blk.dspf",
                "*|DSPF 1.0\n.SUBCKT blk A B\n*|NET A 1e-15\n*|P (A I 0 0 0)\nR1 A A:1 10\nR2 A:1 A:2\n+ 5\nR3 A:2 A:3 rpar\nC5 A:5 B 1e-16\nR6 A:3 A:4 2*rpar\nR4 A:3 B 1\nC7 A:1 zz 1f\n.ENDS\n",
            ),
        ],
    );
    let net = load(&d.main);
    let a = info(&net, "xi", "a", NetView::Logical);
    let p = a.parasitics.as_ref().unwrap();
    assert_eq!((p.r_count, p.r_sum, p.c_count), (4, None, 2), "{p:?}");
    assert!(
        p.caveats[0].contains("3 parasitic values"),
        "{:?}",
        p.caveats
    );
    // a node only on a capacitor (`A:5`, `<net>:` name) is a node of `A`
    let c = info(&net, "xi", "A:5", NetView::Logical);
    assert_eq!(c.net.to_ascii_lowercase(), "a");
    // a node that only a parasitic C touches: no pin, and a caveat
    let z = info(&net, "xi", "zz", NetView::Logical);
    assert_eq!(z.total, 0);
    assert!(
        z.caveats.iter().any(|c| c.contains("only parasitic")),
        "{:?}",
        z.caveats
    );
    assert_eq!(info(&net, "xi", "zz", NetView::Physical).total, 1);
}

// Hierarchical DSPF names: a StarRC-style flat extraction of `top`
// (`top` → `buf` ×2 → `inv` ×2) whose names are paths (`XB0/mid`,
// `XB0/XI0/MN1:G`), back-annotated on the pre-layout hierarchy
// (`dspf_hier/pre.sp`) and included as the netlist of `top`
// (`dspf_hier/post.sp`). The kit `scripts/hspice_kit/dspf_hier/` asked
// HSPICE about such names (`golden/NOTES.md`, Findings, DSPF), and the
// tests that name its decks load them (`kit_deck`).

/// A file of `query/tests/dspf_hier/`.
fn hier_file(name: &str) -> String {
    std::fs::read_to_string(repo(&format!("query/tests/dspf_hier/{name}"))).unwrap()
}

/// `pre.sp` with `edit` applied, and `top.dspf` with `edit_dspf` applied.
fn hier_pre(
    name: &str,
    edit: impl Fn(String) -> String,
    edit_dspf: impl Fn(String) -> String,
) -> (Deck, Netlist) {
    let pre = edit(hier_file("pre.sp"));
    let dspf = edit_dspf(hier_file("top.dspf"));
    let deck = write_deck(name, &[("pre.sp", &pre), ("top.dspf", &dspf)]);
    let net = load(&deck.main);
    (deck, net)
}

/// The parasitics of a net.
fn par(net: &Netlist, scope: &str, name: &str) -> Option<Parasitics> {
    info(net, scope, name, NetView::Logical).parasitics
}

/// The block name and the level of `p`.
fn located(p: &Parasitics) -> (Option<&str>, Option<&str>) {
    (p.dspf_net.as_deref(), p.dspf_scope.as_deref())
}

/// The codes of the DSPF diagnostics, in order.
fn codes(net: &Netlist) -> Vec<String> {
    diags(net)
        .into_iter()
        .filter(|d| d.code.starts_with("dspf"))
        .map(|d| d.code.to_string())
        .collect()
}

fn diag_text(net: &Netlist, code: &str) -> String {
    diags(net)
        .into_iter()
        .find(|d| d.code == code)
        .unwrap_or_else(|| panic!("no {code}: {:?}", diags(net)))
        .message
}

#[test]
fn dspf_hier_blocks_below_the_scope() {
    let net = load(repo("query/tests/dspf_hier/pre.sp"));
    // `*|NET XB0/mid`: net `mid` of `xb0` below the scope `top`
    let mid = par(&net, "xtop.xb0", "mid").expect("parasitics");
    assert_eq!((mid.r_count, mid.c_count, mid.pins), (4, 1, 4));
    assert!(close_rel(mid.r_sum.unwrap(), 50.0, 1e-9), "{mid:?}");
    assert_eq!(located(&mid), (Some("XB0/mid"), Some("xtop")));
    assert!(mid.caveats[0].contains("a path below `xtop`"), "{mid:?}");
    let mid1 = par(&net, "xtop.xb1", "MID").expect("parasitics");
    assert_eq!(located(&mid1), (Some("XB1/mid"), Some("xtop")));
    assert_eq!(mid1.r_count, 2);
    // the nets of the scope itself, as before: no location
    let n1 = par(&net, "xtop", "n1").unwrap();
    assert_eq!(located(&n1), (None, None));
    let s = net.summary();
    let f = &s.dspf[0];
    assert_eq!((f.nets, f.unmatched_nets, f.nets_below), (5, 0, 2));
    let pins = f.instance_pins.clone().unwrap();
    assert_eq!((pins.records, pins.resolved), (11, 11));
    assert!(codes(&net).is_empty(), "{:?}", diags(&net));
    // the JSON of a flat file that fits has neither field
    let flat = load(repo("golden/cases/dspf_backannot/deck.sp"));
    let json = serde_json::to_string(&flat.summary().dspf).unwrap();
    assert!(!json.contains("nets_below") && !json.contains("instance_pins"));
}

#[test]
fn dspf_hier_net_named_from_above() {
    let net = load(repo("query/tests/dspf_hier/pre.sp"));
    // `A` of `xb0` and `A` of `xb0.xi0` are the net `IN` of `top`
    for scope in ["xtop.xb0", "xtop.xb0.xi0"] {
        let p = par(&net, scope, "a").unwrap_or_else(|| panic!("{scope}"));
        assert_eq!(located(&p), (Some("IN"), Some("xtop")), "{scope}");
        assert_eq!(p.r_count, 3);
        assert!(p.caveats[0].contains("top-most name"), "{p:?}");
    }
    // `Y` of `xb0.xi0` is `mid` of `xb0`; `Y` of `xb1.xi1` is `OUT`
    let y = par(&net, "xtop.xb0.xi0", "y").unwrap();
    assert_eq!(located(&y), (Some("XB0/mid"), Some("xtop")));
    let y = par(&net, "xtop.xb1.xi1", "Y").unwrap();
    assert_eq!(located(&y), (Some("OUT"), Some("xtop")));
    // `A` of `xb1.xi1` is `mid` of `xb1`
    let a = par(&net, "xtop.xb1.xi1", "a").unwrap();
    assert_eq!(located(&a), (Some("XB1/mid"), Some("xtop")));
    // a net with no block, at any level, and the levels above the scope
    assert!(par(&net, "xtop.xb0.xi0", "vdd").is_none());
    assert!(par(&net, "xtop", "vdd").is_none());
    assert!(par(&net, "", "in").is_none());
    // the physical view too
    let p = info(&net, "xtop.xb0", "mid", NetView::Physical);
    assert_eq!(p.parasitics.unwrap().dspf_net.as_deref(), Some("XB0/mid"));
}

/// The scope of `.option sim_dspf` is an instance first: as written, or
/// with the `X` of its name left out. HSPICE reads the scope `top` as the
/// instance `xtop` when there is one (kit `hier_scope_twice`: `Nets parsed
/// 2`, 5 new nets with `xtop` and `xtop2`, where the subckt scope `inv`
/// of `flat_scope_def` expands each of its 4 instances), and as the subckt
/// `top` when there is none.
#[test]
fn dspf_hier_scope_instance_and_definition_used_twice() {
    // kit `hier_scope_twice`: `top` used twice (`xtop`, `xtop2`)
    let net = kit_deck("hier_scope_twice");
    assert!(par(&net, "xtop.xb0", "mid").is_some());
    assert!(par(&net, "xtop2.xb0", "mid").is_none());
    let f = &net.summary().dspf[0];
    assert_eq!(
        (f.scope.as_deref(), f.subckt.as_deref()),
        (Some("top"), Some("top"))
    );
    // kits `hier_scope_twice_ac` and `hier_scope_twice_ac_rev`: a 1 Mohm
    // block gives vm(out) = 9.9701e-04 for `xtop` and 0.3333 (no block) for
    // `xtop2`, whichever `X` line comes first
    for deck in ["hier_scope_twice_ac", "hier_scope_twice_ac_rev"] {
        let net = kit_deck(deck);
        let p = par(&net, "xtop.xb0", "mid").unwrap_or_else(|| panic!("{deck}"));
        assert!(close_rel(p.r_sum.unwrap(), 1e6 + 1.0, 1e-9), "{p:?}");
        assert!(par(&net, "xtop2.xb0", "mid").is_none(), "{deck}");
    }
    // kit `hier_scope_x_dropped`: `xa` and `xtop`: `xtop` only
    let net = kit_deck("hier_scope_x_dropped");
    assert!(par(&net, "xtop.xb0", "mid").is_some());
    assert!(par(&net, "xa.xb0", "mid").is_none());
    // kit `hier_scope_twice_names`: `xa` and `xb`, no `xtop`: the subckt
    // `top`, so both instances (vm(out) and vm(out2) = 9.9701e-04)
    let net = kit_deck("hier_scope_twice_names");
    for scope in ["xa.xb0", "xb.xb0"] {
        assert!(par(&net, scope, "mid").is_some(), "{scope}");
    }
    // the same in the hierarchy of `pre.sp`, and through the ports
    let (_d, net) = hier_pre(
        "hier_twice",
        |t| {
            t.replace(
                "xtop in out vdd 0 top\n",
                "xa in out vdd 0 top\nxb in out2 vdd 0 top\n",
            )
        },
        |t| t,
    );
    for (scope, top) in [("xa.xb0", "xa"), ("xb.xb0", "xb")] {
        let p = par(&net, scope, "mid").unwrap_or_else(|| panic!("{scope}"));
        assert_eq!(located(&p).1, Some(top));
    }
    assert!(par(&net, "xb.xb1.xi0", "a").is_some());
    // the scope is one instance as written: that one only
    let (_d, net) = hier_pre(
        "hier_instance",
        |t| {
            t.replace(
                "xtop in out vdd 0 top\n",
                "xtop in out vdd 0 top\nxtop2 in out2 vdd 0 top\n",
            )
            .replace("sim_dspf=\"top top.dspf\"", "sim_dspf=\"xtop top.dspf\"")
        },
        |t| t,
    );
    assert!(par(&net, "xtop.xb0", "mid").is_some());
    assert!(par(&net, "xtop.xb0.xi0", "a").is_some());
    assert!(par(&net, "xtop2.xb0", "mid").is_none());
    assert!(par(&net, "xtop2.xb0.xi0", "a").is_none());
    assert_eq!(net.summary().dspf[0].nets_below, 2);
}

#[test]
fn dspf_hier_subckt_inside_and_outside_the_scope() {
    // `buf` is also used at the top level, outside the scope `top` (the
    // instance `xtop`)
    let (_d, net) = hier_pre(
        "hier_outside",
        |t| {
            t.replace(
                "xtop in out vdd 0 top\n",
                "xtop in out vdd 0 top\nxbuf in o3 vdd 0 buf\n",
            )
        },
        |t| t,
    );
    assert!(par(&net, "xtop.xb0", "mid").is_some());
    assert!(par(&net, "xbuf", "mid").is_none());
    assert!(par(&net, "xbuf.xi0", "a").is_none());
    let buf = net.subckt_info("buf", &all_page()).unwrap();
    assert!(buf.parasitics.is_none());
    let c = buf
        .caveats
        .iter()
        .find(|c| c.contains("sim_dspf"))
        .expect("caveat");
    assert!(
        c.contains(
            "names 2 instances of `buf` below the instance `xtop` (`xb0`, `xb1`), and 2 `*|NET` blocks"
        ),
        "{c}"
    );
    assert!(c.contains("an instance of `buf` elsewhere has none"), "{c}");
    let inv = net.subckt_info("inv", &all_page()).unwrap();
    assert!(
        inv.caveats
            .iter()
            .any(|c| c.contains("names 4 instances of `inv`")),
        "{:?}",
        inv.caveats
    );
    // the scope itself has no such caveat
    let top = net.subckt_info("top", &all_page()).unwrap();
    assert!(top.caveats.is_empty(), "{:?}", top.caveats);
}

#[test]
fn dspf_hier_literal_name_first() {
    // a net of `top` written `XB0/mid` in the pre-layout netlist: the
    // block is that net, as before
    let (_d, net) = hier_pre(
        "hier_literal",
        |t| {
            t.replace(
                "XB1 n1 OUT VDD VSS buf\n",
                "XB1 n1 OUT VDD VSS buf\nR9 XB0/mid 0 1k\n",
            )
        },
        |t| t,
    );
    let p = par(&net, "xtop", "xb0/mid").unwrap();
    assert_eq!(located(&p), (None, None));
    assert!(par(&net, "xtop.xb0", "mid").is_none());
    assert_eq!(net.summary().dspf[0].nets_below, 1);
}

#[test]
fn dspf_hier_names_that_do_not_fit() {
    let (_d, net) = hier_pre(
        "hier_misses",
        |t| t,
        |t| {
            t.replace(
                "*|NET OUT 8e-16\n",
                "*|NET XB9/mid 1e-15\nR20 XB9/mid XB9/mid:1 1\n\
*|NET XB0/nosuch 1e-15\nR21 XB0/nosuch XB0/nosuch:1 1\n\
*|NET XB0/XI0/MN1/z 1e-15\nR22 XB0/XI0/MN1/z XB0/XI0/MN1/z:1 1\n\
*|NET floating 1e-15\nR23 floating floating:1 1\n\
*|NET OUT 8e-16\n\
*|I (XB0/XI0/MN9:G XB0/XI0/MN9 G I 0 0 0)\n\
*|I (XB0/XI0/MN1:Q XB0/XI0/MN1 Q I 0 0 0)\n\
*|I (XB0/XQ/MN1:G XB0/XQ/MN1 G I 0 0 0)\n\
*|I (XB0/XI1:A XB0/XI1 A I 0 0 0)\n\
*|I (XB0/XI1:Z XB0/XI1 Z I 0 0 0)\n",
            )
        },
    );
    assert_eq!(
        codes(&net),
        [
            "dspf_net_unmatched",
            "dspf_path_instance_missing",
            "dspf_path_net_missing",
            "dspf_device_missing",
            "dspf_pin_unknown"
        ]
    );
    // the existing diagnostic: a name with no divider
    assert_eq!(
        diag_text(&net, "dspf_net_unmatched"),
        "1 of the 9 `*|NET` blocks of `top.dspf` name no net of `top` (`floating`): they give no parasitics (HSPICE: \"no match for net\")"
    );
    assert_eq!(
        diag_text(&net, "dspf_path_instance_missing"),
        "2 `*|NET` blocks and 1 `*|I` record of `top.dspf` name a path through an instance that `top` does not have below it: `XB9/mid` (no `XB9` in `top`), `XB0/XI0/MN1/z` (`MN1` in `inv` at `xb0.xi0` is a mosfet, not an instance), `XB0/XQ/MN1` of `*|NET OUT` (no `XQ` in `buf` at `xb0`): the blocks give no parasitics, and HSPICE does not expand the `*|NET` block that holds such a record (HSPICE: \"netlist missing instance\"): its net gets none of the R and C of the block, only the total capacitance of its `*|NET` line as one capacitor"
    );
    assert_eq!(
        diag_text(&net, "dspf_path_net_missing"),
        "1 `*|NET` block of `top.dspf` names a net that the instance at the end of the path does not have: `XB0/nosuch` (no net `nosuch` in `buf` at `xb0`): they give no parasitics"
    );
    assert!(
        diag_text(&net, "dspf_device_missing")
            .contains("`XB0/XI0/MN9` of `*|NET OUT` (no `MN9` in `inv` at `xb0.xi0`)")
    );
    let pin = diag_text(&net, "dspf_pin_unknown");
    assert!(pin.starts_with("2 `*|I` records"), "{pin}");
    assert!(
        pin.contains("`XB0/XI0/MN1:Q` (a mosfet with 4 pins; default terminal names D, G, S, B)"),
        "{pin}"
    );
    assert!(
        pin.contains("`XB0/XI1:Z` (subckt `inv` has no port `Z`)"),
        "{pin}"
    );
    let f = &net.summary().dspf[0];
    assert_eq!((f.nets, f.unmatched_nets, f.nets_below), (9, 4, 2));
    let p = f.instance_pins.clone().unwrap();
    // 11 + 5 records: the port `A` of `XB0/XI1` fits
    assert_eq!((p.records, p.resolved), (16, 12));
    // the blocks that fit still give parasitics
    assert!(par(&net, "xtop.xb0", "mid").is_some());
    // `OUT` holds the records of a missing instance and device: HSPICE
    // does not expand it (a pin that names no terminal does not stop it)
    let out = par(&net, "xtop", "out").unwrap();
    assert_eq!((out.r_count, out.c_count), (0, 1), "{out:?}");
    assert!(close_rel(out.c_sum.unwrap(), 8e-16, 1e-9), "{out:?}");
    assert_eq!(f.nets_not_expanded, 1);
}

/// The deck `name` of the kit `scripts/hspice_kit/dspf_hier`, run in
/// HSPICE P-2019.06 (its listing is `hspice.lis` next to it).
fn kit_deck(name: &str) -> Netlist {
    load(repo(&format!(
        "scripts/hspice_kit/dspf_hier/{name}/deck.sp"
    )))
}

/// What HSPICE writes for a block that it does not expand: no R, and
/// the total capacitance of the `*|NET` line as one capacitor.
fn assert_not_expanded(p: &Parasitics, block: &str, total_cap: f64) {
    assert_eq!((p.r_count, p.r_sum, p.c_count), (0, Some(0.0), 1), "{p:?}");
    assert!(close_rel(p.c_sum.unwrap(), total_cap, 1e-9), "{p:?}");
    let not = format!(
        "HSPICE does not expand the `*|NET {block}` block of `top.dspf`: a `*|I` record of it names an element that is not there"
    );
    assert!(
        p.caveats.iter().any(|c| c.starts_with(&not)),
        "{:?}",
        p.caveats
    );
}

/// A `*|I` record whose path names an element that is not there stops the
/// expansion of its whole block. HSPICE lists the net under "were not
/// expanded" (`netlist missing instance "TOP/XB0/XI9/MN1"`), counts
/// `error net 1`, and writes the R of `n1` only (2 of 5).
#[test]
fn dspf_hier_missing_instance_is_not_expanded() {
    // kit `hier_missing_instance`: `XB0/XI9/MN1` in `*|NET XB0/mid`
    let net = kit_deck("hier_missing_instance");
    let mid = par(&net, "xtop.xb0", "mid").expect("parasitics");
    assert_not_expanded(&mid, "XB0/mid", 2e-15);
    assert_eq!(located(&mid), (Some("XB0/mid"), Some("xtop")));
    // a net below that the ports join to it: `Y` of `xb0.xi0`
    let y = par(&net, "xtop.xb0.xi0", "y").unwrap();
    assert_not_expanded(&y, "XB0/mid", 2e-15);
    // the control net is expanded
    let n1 = par(&net, "xtop", "n1").unwrap();
    assert_eq!((n1.r_count, n1.c_count, n1.caveats.len()), (2, 1, 0));
    let f = &net.summary().dspf[0];
    assert_eq!(
        (f.nets, f.unmatched_nets, f.nets_below, f.nets_not_expanded),
        (2, 0, 1, 1)
    );
    assert_eq!(codes(&net), ["dspf_path_instance_missing"]);
    let d = diag_text(&net, "dspf_path_instance_missing");
    assert!(
        d.starts_with("1 `*|I` record of `top.dspf` names a path through an instance that `top` does not have below it: `XB0/XI9/MN1` of `*|NET XB0/mid` (no `XI9` in `buf` at `xb0`): HSPICE does not expand the `*|NET` block that holds such a record (HSPICE: \"netlist missing instance\")"),
        "{d}"
    );
    // kit `hier_missing_device`: a device that is not there (`XB0/XI0/MN9`)
    let net = kit_deck("hier_missing_device");
    assert_not_expanded(&par(&net, "xtop.xb0", "mid").unwrap(), "XB0/mid", 2e-15);
    assert_eq!(codes(&net), ["dspf_device_missing"]);
    let d = diag_text(&net, "dspf_device_missing");
    assert!(
        d.contains("`XB0/XI0/MN9` of `*|NET XB0/mid` (no `MN9` in `inv` at `xb0.xi0`): HSPICE does not expand"),
        "{d}"
    );
    // kit `flat_missing_device`: flat names, the scope the subckt `inv` (4
    // instances, each listed as not expanded): `MN9` in `*|NET ai`
    let net = kit_deck("flat_missing_device");
    for inv in [
        "xtop.xb0.xi0",
        "xtop.xb0.xi1",
        "xtop.xb1.xi0",
        "xtop.xb1.xi1",
    ] {
        assert_not_expanded(&par(&net, inv, "ai").unwrap(), "ai", 2e-15);
        assert_eq!(par(&net, inv, "y").unwrap().r_count, 2, "{inv}");
    }
    assert_eq!(net.summary().dspf[0].nets_not_expanded, 1);
    assert!(
        diag_text(&net, "dspf_device_missing").contains("`MN9` of `*|NET ai` (no `MN9` in `inv`)")
    );
    // kit `hier_lumpcap_ac`: the capacitor is the total of the `*|NET`
    // line (1n), not the sum of the C of the block (3 x 1p): the `.ac`
    // gives vm(out) = 1.5892e-05 at 10 kHz, as a 1n on `mid` does
    let net = kit_deck("hier_lumpcap_ac");
    assert_not_expanded(&par(&net, "xtop.xb0", "mid").unwrap(), "XB0/mid", 1e-9);
}

#[test]
fn dspf_hier_header_characters() {
    // `*|DIVIDER .` and `*|DELIMITER #`, per file
    let (_d, net) = hier_pre(
        "hier_header",
        |t| t,
        |t| {
            t.replace('/', ".").replace(':', "#").replace(
                "C5 OUT VSS 5e-16\n",
                "C5 OUT VSS 5e-16\nC6 OUT#7 VSS 1e-16\n",
            )
        },
    );
    let mid = par(&net, "xtop.xb0", "mid").unwrap();
    assert_eq!(located(&mid), (Some("XB0.mid"), Some("xtop")));
    assert!(mid.caveats[0].contains("the divider is `.`"), "{mid:?}");
    // `OUT#7` is a node of `OUT` by the delimiter `#`
    let out = par(&net, "xtop", "out").unwrap();
    assert_eq!(out.c_count, 2);
    let f = &net.summary().dspf[0];
    assert_eq!((f.unmatched_nets, f.nets_below), (0, 2));
    assert_eq!(f.instance_pins.clone().unwrap().resolved, 11);
    assert!(codes(&net).is_empty(), "{:?}", diags(&net));
    // a `*|I` record with its first field only: split at the delimiter
    let (_d, net) = hier_pre(
        "hier_delimiter_split",
        |t| t,
        |t| {
            t.replace("*|DELIMITER :", "*|DELIMITER #").replace(
                "*|I (XB1/XI1/MN1:D XB1/XI1/MN1 D B 0 0 0)",
                "*|I (XB1/XI1/MN1#D)",
            )
        },
    );
    let p = net.summary().dspf[0].instance_pins.clone().unwrap();
    assert_eq!((p.records, p.resolved), (11, 11));
}

#[test]
fn dspf_hier_letter_case() {
    let (_d, net) = hier_pre(
        "hier_case",
        |t| t.replace("XB0 IN n1", "xB0 IN n1"),
        |t| {
            t.replace("XB0/mid", "Xb0/MiD")
                .replace("XB0/XI0/MN1", "xb0/Xi0/mN1")
        },
    );
    let mid = par(&net, "XTOP.XB0", "Mid").unwrap();
    assert_eq!(located(&mid), (Some("Xb0/MiD"), Some("xtop")));
    let f = &net.summary().dspf[0];
    assert_eq!((f.unmatched_nets, f.nets_below), (0, 2));
    assert_eq!(f.instance_pins.clone().unwrap().resolved, 11);
}

/// `*|I` records that put the element letter in front of the path, as the
/// instance section does: HSPICE does not drop the letter. The kit deck
/// `hier_device_letter` (`MXB0/XI0/MN1`, `MXB0/XI0/MP1` in `*|NET XB0/mid`)
/// gives `netlist missing instance "TOP/MXB0/XI0/MN1"` (and `MP1`), and
/// the net is not expanded (`error net 1`, 2 of 5 R written).
#[test]
fn dspf_hier_device_letter() {
    let net = kit_deck("hier_device_letter");
    assert_not_expanded(&par(&net, "xtop.xb0", "mid").unwrap(), "XB0/mid", 2e-15);
    let p = net.summary().dspf[0].instance_pins.clone().unwrap();
    assert_eq!((p.records, p.resolved), (5, 3));
    assert_eq!(codes(&net), ["dspf_path_instance_missing"]);
    let d = diags(&net)
        .into_iter()
        .find(|d| d.code == "dspf_path_instance_missing")
        .unwrap();
    assert_eq!(d.level, netlist_query::Level::Warning);
    assert!(
        d.message.starts_with(
            "2 `*|I` records of `top.dspf` name a path through an instance that `top` does not have below it: `MXB0/XI0/MN1` of `*|NET XB0/mid` (no `MXB0` in `top`, and HSPICE does not read the path without its letter as `XB0/XI0/MN1`)"
        ),
        "{}",
        d.message
    );
}

/// The decks of the kit that HSPICE expands as netlist-db matches them
/// (`expanded 2`, `error net 0`; `golden/NOTES.md`, Findings, DSPF).
#[test]
fn dspf_hier_kit_decks_that_expand() {
    let cases = [
        ("hier_one_level", "xtop.xb0", "mid", "XB0/mid", 3),
        ("hier_two_levels", "xtop.xb0.xi0", "ai", "XB0/XI0/ai", 3),
        ("hier_scope_instance", "xtop.xb0", "mid", "XB0/mid", 3),
        ("hier_divider", "xtop.xb0", "mid", "XB0|mid", 3),
        ("hier_case", "xtop.xb0", "mid", "xb0/MID", 3),
        ("hier_net_from_above", "xtop.xb0.xi0", "a", "IN", 2),
    ];
    for (deck, scope, name, block, r) in cases {
        let net = kit_deck(deck);
        let p = par(&net, scope, name).unwrap_or_else(|| panic!("{deck}"));
        assert_eq!(p.dspf_net.as_deref(), Some(block), "{deck}");
        assert_eq!(p.r_count, r, "{deck}");
        assert_eq!(par(&net, "xtop", "n1").unwrap().r_count, 2, "{deck}");
        assert!(codes(&net).is_empty(), "{deck}: {:?}", diags(&net));
        assert_eq!(net.summary().dspf[0].nets_not_expanded, 0, "{deck}");
    }
    // kit `flat_scope_def`: the subckt scope `inv`, each of its 4 instances
    let net = kit_deck("flat_scope_def");
    for inv in [
        "xtop.xb0.xi0",
        "xtop.xb0.xi1",
        "xtop.xb1.xi0",
        "xtop.xb1.xi1",
    ] {
        assert_eq!(par(&net, inv, "ai").unwrap().r_count, 3, "{inv}");
        assert_eq!(par(&net, inv, "y").unwrap().r_count, 2, "{inv}");
    }
    assert!(codes(&net).is_empty(), "{:?}", diags(&net));
}

/// A `*|I` record whose pin names no terminal of its element does not stop
/// the expansion: the kit deck `hier_pin_unknown` (`XB0/XI1/RA:Q` in
/// `*|NET XB0/mid`) gives `error net 0`, 5 R written, and no message.
#[test]
fn dspf_hier_pin_unknown_is_expanded() {
    let net = kit_deck("hier_pin_unknown");
    let mid = par(&net, "xtop.xb0", "mid").unwrap();
    assert_eq!((mid.r_count, mid.c_count, mid.pins), (3, 1, 4), "{mid:?}");
    assert_eq!(net.summary().dspf[0].nets_not_expanded, 0);
    assert_eq!(codes(&net), ["dspf_pin_unknown"]);
    let d = diag_text(&net, "dspf_pin_unknown");
    assert!(d.contains("`XB0/XI1/RA:Q` (a resistor with 2 pins"), "{d}");
    assert!(
        d.ends_with(
            ": the pins are not matched. HSPICE expands the net all the same, with no message"
        ),
        "{d}"
    );
}

/// `post.sp` (the DSPF included as the netlist of `top`) with `edit_dspf`
/// applied to `top.dspf` and `edit` to `post.sp`.
fn hier_post(
    name: &str,
    edit: impl Fn(String) -> String,
    edit_dspf: impl Fn(String) -> String,
) -> (Deck, Netlist) {
    let post = edit(hier_file("post.sp"));
    let dspf = edit_dspf(hier_file("top.dspf"));
    let deck = write_deck(name, &[("post.sp", &post), ("top.dspf", &dspf)]);
    let net = load(&deck.main);
    (deck, net)
}

#[test]
fn dspf_flat_answers_hierarchical_element_paths() {
    let net = load(repo("query/tests/dspf_hier/post.sp"));
    // the literal name answers as before
    let lit = net.element_info("xtop.mxb0/xi0/mn1").unwrap();
    assert!(lit.caveats.is_empty(), "{:?}", lit.caveats);
    // the path of the hierarchy the names came from: the device-letter form
    for asked in ["xtop.xb0.xi0.mn1", "XTOP.Xb0.XI0.mN1"] {
        let e = net.element_info(asked).unwrap();
        assert_eq!(e.path, "xtop.mxb0/xi0/mn1", "{asked}");
        assert_eq!(e.kind, "mosfet");
        assert_eq!(e.pins, lit.pins);
        assert!(
            e.caveats[0].starts_with(&format!(
                "`{}` names no element as written: it is read as `xtop.mxb0/xi0/mn1`, because the DSPF `",
                asked.to_ascii_lowercase()
            )),
            "{:?}",
            e.caveats
        );
        assert!(
            e.caveats[0].contains("included as the netlist of `top`, flattens the levels below `xtop` into names joined by `/`"),
            "{:?}",
            e.caveats
        );
    }
    let r = net.resolve_element("xtop.xb1.xi1.mp1").unwrap();
    assert_eq!(r.path, "xtop.mxb1/xi1/mp1");
    let m = net
        .resolve_model("xtop.xb1.xi1.mp1", &[], &all_page())
        .unwrap();
    assert_eq!(m.path, "xtop.mxb1/xi1/mp1");
    // a path that names nothing either way: the error as before
    let err = net
        .element_info("xtop.xb0.xi9.mn1")
        .unwrap_err()
        .to_string();
    assert!(err.contains("no element named `xtop.xb0.xi9.mn1`"), "{err}");
}

#[test]
fn dspf_flat_answers_hierarchical_scopes() {
    let net = load(repo("query/tests/dspf_hier/post.sp"));
    let mid = info(&net, "xtop.xb0", "mid", NetView::Logical);
    assert_eq!((mid.scope.as_str(), mid.net.as_str()), ("xtop", "XB0/mid"));
    let lit = info(&net, "xtop", "XB0/mid", NetView::Logical);
    assert_eq!(pins(&mid), pins(&lit));
    assert_eq!(mid.parasitics, lit.parasitics);
    assert!(
        mid.caveats[0].starts_with("`xtop.xb0` is no instance: the DSPF `"),
        "{:?}",
        mid.caveats
    );
    assert!(mid.caveats[0].contains("names that start with `xb0/`"));
    // a pin node of a level below: the net of its block
    let g = info(&net, "xtop.xb0.xi0", "MN1:G", NetView::Logical);
    assert_eq!(g.net, "IN");
    // a full node name below the scope
    let full = info(&net, "xtop", "xb0.mid", NetView::Logical);
    assert_eq!(full.net, "XB0/mid");
    // a trace starts there
    let t = net
        .trace_net("xtop.xb0", "mid", TraceDir::Up, 2, &all_page())
        .unwrap();
    assert_eq!(t.scope, "xtop");
    // a level that is not there, and the parameters of a flattened level
    let err = net
        .net_info("xtop.nosuch", "mid", NetView::Logical, &all_page())
        .unwrap_err()
        .to_string();
    assert!(err.contains("no element named `xtop.nosuch`"), "{err}");
    let err = net.resolve_param("xtop.xb0", "w").unwrap_err().to_string();
    assert!(
        err.contains("`xtop.xb0` is no instance") && err.contains("no parameter scope of its own"),
        "{err}"
    );
    // a net that the level does not have
    let err = net
        .net_info("xtop.xb0", "nosuch", NetView::Logical, &all_page())
        .unwrap_err()
        .to_string();
    assert!(err.contains("xb0/nosuch"), "{err}");
}

#[test]
fn dspf_flat_kept_cell_and_literal_first() {
    // the instance section keeps `inv` as a cell at `XB0/XI1`, and `top`
    // has a literal instance `XB1` of a cell whose `MN1` is also a
    // flattened device `MXB1/MN1`
    let (_d, net) = hier_post(
        "flat_cell",
        |t| {
            t.replace(
                ".include 'top.dspf'\n",
                ".include 'top.dspf'\n.subckt inv A Y VDD VSS\nMN1 Y A VSS VSS nch W=1u L=0.1u\nMP1 Y A VDD VDD pch W=2u L=0.1u\n.ends\n.subckt one a\nMN1 a a 0 0 nch\n.ends\n",
            )
        },
        |t| {
            t.replace(
                "MXB0/XI1/MN1 XB0/XI1/MN1:D XB0/XI1/MN1:G VSS VSS nch W=1u L=0.1u\nMXB0/XI1/MP1 XB0/mid XB0/XI1/MP1:G VDD VDD pch W=2u L=0.1u\n",
                "XB0/XI1 XB0/XI1/MN1:G XB0/XI1/MN1:D VDD VSS inv\n",
            )
            .replace(".ENDS", "XB1 n1 one\nMXB1/MN1 n1 n1 VSS VSS nch\n.ENDS")
        },
    );
    let e = net.element_info("xtop.xb0.xi1.mn1").unwrap();
    assert_eq!(
        (e.path.as_str(), e.def.as_str()),
        ("xtop.xb0/xi1.mn1", "inv")
    );
    assert!(
        e.caveats[0].contains("read as `xtop.xb0/xi1.mn1`"),
        "{:?}",
        e.caveats
    );
    // the literal reading first: `XB1` of `top`, then its `MN1`
    let e = net.element_info("xtop.xb1.mn1").unwrap();
    assert_eq!((e.path.as_str(), e.def.as_str()), ("xtop.xb1.mn1", "one"));
    assert!(e.caveats.is_empty(), "{:?}", e.caveats);
}

#[test]
fn dspf_flat_other_divider() {
    let (_d, net) = hier_post("flat_pipe", |t| t, |t| t.replace('/', "|"));
    let e = net.element_info("xtop.xb0.xi0.mn1").unwrap();
    assert_eq!(e.path, "xtop.mxb0|xi0|mn1");
    assert!(e.caveats[0].contains("joined by `|`"), "{:?}", e.caveats);
    let mid = info(&net, "xtop.xb1", "mid", NetView::Logical);
    assert_eq!(mid.net, "XB1|mid");
    assert!(mid.parasitics.is_some());
}

/// A DSPF of top-level lines included into two definitions: both hold its
/// blocks, as both count its parasitics.
#[test]
fn dspf_included_into_two_definitions() {
    let dspf: String = inv_dspf()
        .lines()
        .filter(|l| !l.starts_with(".SUBCKT") && !l.starts_with(".ENDS"))
        .map(|l| format!("{l}\n"))
        .collect();
    let main = "* t\n.model nch nmos level=1\n.model pch pmos level=1\n.subckt inv A Y VDD VSS\n.include 'f.dspf'\n.ends\n.subckt inv2 A Y VDD VSS\n.include 'f.dspf'\n.ends\nxi in out vdd 0 inv\nxj out o2 vdd 0 inv2\nvdd vdd 0 1\n.end\n";
    let d = write_deck("two_defs", &[("main.sp", main), ("f.dspf", &dspf)]);
    let net = load(&d.main);
    for (scope, def) in [("xi", "inv"), ("xj", "inv2")] {
        let a = info(&net, scope, "A", NetView::Logical);
        let p = a
            .parasitics
            .unwrap_or_else(|| panic!("{scope}: no parasitics"));
        assert_eq!((p.r_count, p.c_count), (3, 2), "{scope}");
        let sub = net.subckt_info(def, &all_page()).unwrap();
        let counts = sub.parasitics.unwrap();
        assert_eq!((counts.resistors, counts.capacitors), (5, 3), "{scope}");
    }
}

/// A port that is a node of a DSPF net of another name: `net_info` and
/// `trace_net` agree that the net is on the port (the trace goes up
/// through it, and `is_port` says so).
#[test]
fn dspf_port_on_a_net_of_another_name() {
    let dspf = "*|DSPF 1.0\n.SUBCKT blk A Y\n*|NET n1 1e-15\n*|P (A I 0 0 0)\nR1 A n1:1 10\nR2 n1:1 M1:G 5\n* Instance Section\nM1 Y M1:G 0 0 n\n.ENDS\n";
    let main = "* t\n.model n nmos level=1\n.include 'blk.dspf'\nxi in out blk\nv1 in 0 1\n.end\n";
    let d = write_deck("port_other_name", &[("main.sp", main), ("blk.dspf", dspf)]);
    let net = load(&d.main);
    let n1 = info(&net, "xi", "n1", NetView::Logical);
    let up = net
        .trace_net("xi", "n1", TraceDir::Up, 3, &all_page())
        .unwrap();
    assert_eq!(up.hops.items.len(), 1, "{up:?}");
    assert!(n1.is_port, "{n1:?}");
}

/// The device-letter form is one rule, the letter of the last name by the
/// divider: a path that writes the levels with the file's divider in one
/// name reads as the path with dots does.
#[test]
fn dspf_device_letter_of_a_name_with_the_divider() {
    let net = load(repo("query/tests/dspf_hier/post.sp"));
    for asked in ["xtop.xb0.xi0.mn1", "xtop.XB0/XI0/MN1"] {
        let e = net.element_info(asked).unwrap();
        assert_eq!(e.path, "xtop.mxb0/xi0/mn1", "{asked}");
    }
}

/// The levels that a DSPF flattens come from the parasitic lines of every
/// block of the definition: a first block with no parasitic line does not
/// hide those of the later blocks (`XB0/XQ/` here, which no device names).
#[test]
fn dspf_flat_levels_of_every_block() {
    let dspf = "*|DSPF 1.5\n*|DIVIDER /\n.SUBCKT top A B\n*|NET A 1e-15\n*|P (A I 0 0 0)\n*|NET B 1e-15\n*|P (B I 0 0 0)\nR1 B XB0/XQ/n1 1\nR2 XB0/XQ/n1 XB0/XQ/n2 1\nC1 XB0/XQ/n2 0 1f\n.ENDS\n";
    let main = "* t\n.include 'top.dspf'\nxtop a b top\n.end\n";
    let d = write_deck("flat_levels", &[("main.sp", main), ("top.dspf", dspf)]);
    let net = load(&d.main);
    let n2 = info(&net, "xtop.xb0.xq", "n2", NetView::Logical);
    assert_eq!((n2.scope.as_str(), n2.net.as_str()), ("xtop", "B"));
    assert!(
        n2.caveats[0].contains("names that start with `xb0/xq/`"),
        "{:?}",
        n2.caveats
    );
}

/// A block whose parasitic lines are in no definition (a `.SUBCKT` line
/// that the parser skips) goes to the fallback, the top level here, and
/// its parasitics are counted there.
#[test]
fn dspf_fallback_block_is_counted() {
    let dspf =
        "*|DSPF 1.5\n.SUBCKT\n*|NET A 1e-15\n*|P (A I 0 0 0)\nR1 A A:1 5\nC1 A:1 0 1f\n.ENDS\n";
    let main = "* t\n.include 'x.dspf'\nv1 a 0 1\n.end\n";
    let d = write_deck("fallback_count", &[("main.sp", main), ("x.dspf", dspf)]);
    let net = load(&d.main);
    let s = net.summary();
    assert_eq!((s.dspf[0].resistors, s.dspf[0].capacitors), (1, 1));
    let par = s.expanded_parasitics.clone().unwrap_or_default();
    assert_eq!(
        (par.get("resistor").copied(), par.get("capacitor").copied()),
        (Some(1), Some(1)),
        "{par:?}"
    );
    let a = info(&net, "", "a", NetView::Logical);
    assert_eq!(a.parasitics.map(|p| p.r_count), Some(1));
}
