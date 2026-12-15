//! The folded design: which instances are one cell, and what is on the
//! boundary of a cell.
mod common;
use common::{cells, deck, design};
use netlist_check::design::{GROUND, Kind, NO_NET, Polarity};

const MODELS: &str = ".model nch nmos level=54\n.model pch pmos level=54\n";

const INV: &str = "\
.subckt inv a y w=1u
mp y a vdd vdd pch w='2*w' l=0.1u
mn y a 0 0 nch w=w l=0.1u
.ends
";

#[test]
fn instances_with_the_same_values_are_one_cell() {
    let text = format!(
        "* chain\n.global vdd\n{MODELS}{INV}\
         .subckt buf a y\nx1 a m inv\nx2 m y inv w=2u\n.ends\n\
         x1 in n1 buf\nx2 n1 n2 buf\nx3 n2 n3 buf\nx4 n3 out inv\n.end\n"
    );
    let design = design("fold", &text);
    // inv with w=1u, inv with w=2u, buf, the top level
    assert_eq!(design.cells.len(), 4);
    let mut invs = cells(&design, "inv");
    invs.sort_by(|a, b| a.devices[1].w.total_cmp(&b.devices[1].w));
    let [small, large] = invs[..] else {
        panic!("two cells of inv");
    };
    assert_eq!((small.copies, large.copies), (4, 3));
    assert_eq!((small.devices[1].w, small.devices[0].w), (1e-6, 2e-6));
    assert_eq!((large.devices[1].w, large.devices[0].w), (2e-6, 4e-6));
    assert_eq!(small.devices[0].kind, Kind::Mos(Polarity::P));
    assert_eq!(small.devices[1].kind, Kind::Mos(Polarity::N));
    assert_eq!(cells(&design, "buf")[0].copies, 3);
    assert_eq!(design.cell(design.root).copies, 1);
    assert_eq!(design.path_of(design.root), "");
}

#[test]
fn a_parameter_read_two_levels_down_splits_the_cells() {
    // `buf` does not name `w`, but the `inv` in it reads it
    let text = format!(
        "* passed down\n.option parhier=local\n.global vdd\n{MODELS}\
         .subckt inv a y\nmn y a 0 0 nch w=w l=0.1u\n.ends\n\
         .subckt buf a y w=1u\nx1 a y inv\n.ends\n\
         x1 a b buf\nx2 b c buf\nx3 c d buf w=3u\n.end\n"
    );
    let design = design("passed_down", &text);
    let mut widths: Vec<(f64, u64)> = cells(&design, "inv")
        .iter()
        .map(|cell| (cell.devices[0].w, cell.copies))
        .collect();
    widths.sort_by(|a, b| a.0.total_cmp(&b.0));
    assert_eq!(widths, [(1e-6, 2), (3e-6, 1)]);
    assert_eq!(cells(&design, "buf").len(), 2);
}

#[test]
fn ports_then_global_nets_are_the_boundary() {
    let text = format!(
        "* boundary\n.global vdd\n{MODELS}{INV}\
         .subckt tied a vdd gnd\nx1 a y inv\n.ends\n\
         x1 in out inv\nx2 in vdd 0 tied\n.end\n"
    );
    let design = design("boundary", &text);
    let inv = cells(&design, "inv")[0];
    let net = |name| inv.net_named(name).unwrap();
    assert_eq!(inv.boundary, [net("a"), net("y"), GROUND, net("vdd")]);
    // a port on a `.global` net or on ground is no way in
    let tied = cells(&design, "tied")[0];
    let vdd = tied.net_named("vdd").unwrap();
    assert_eq!(
        tied.boundary,
        [tied.net_named("a").unwrap(), NO_NET, NO_NET, GROUND, vdd]
    );
    // the call of `inv` in `tied` has the net of `tied` on each of them
    let call = &tied.calls[0];
    assert_eq!(call.nets.len(), inv.boundary.len());
    assert_eq!(call.nets[2..], [GROUND, vdd]);
}

#[test]
fn a_definition_in_sight_makes_another_cell() {
    // each of `one` and `two` has its own `leaf`
    let text = "* nested\n\
        .subckt one a\n.subckt leaf a\nr1 a 0 1k\n.ends\nx1 a leaf\n.ends\n\
        .subckt two a\n.subckt leaf a\nc1 a 0 1p\n.ends\nx1 a leaf\n.ends\n\
        x1 n one\nx2 n two\nx3 n one\n.end\n";
    let design = design("nested", text);
    let kinds: Vec<Kind> = cells(&design, "leaf")
        .iter()
        .map(|c| c.devices[0].kind)
        .collect();
    assert_eq!(kinds, [Kind::Resistor, Kind::Capacitor]);
    assert_eq!(cells(&design, "one")[0].copies, 2);
    assert_eq!(design.cells.len(), 5);
}

#[test]
fn connect_joins_two_nodes() {
    let text =
        "* connect\n.subckt c a b\n.connect a b\nr1 a x 1k\nr2 b y 1k\n.ends\nx1 n m c\n.end\n";
    let design = design("connect", text);
    let cell = cells(&design, "c")[0];
    assert_eq!(cell.devices[0].pins[0], cell.devices[1].pins[0]);
    assert_eq!(cell.boundary[0], cell.boundary[1]);
}

#[test]
fn a_subckt_that_calls_a_function_is_not_folded() {
    let text = "* function\n.param twice(x)='2*x'\n\
        .subckt r a b\nr1 a b 'twice(1k)'\n.ends\nx1 a b r\nx2 b c r\n.end\n";
    let design = design("function", text);
    let cells = cells(&design, "r");
    assert_eq!(cells.len(), 2);
    assert_eq!(cells[0].devices[0].value, 2e3);
}

#[test]
fn the_root_can_be_a_subckt() {
    let text = format!("* library\n.global vdd\n{MODELS}{INV}");
    let path = deck("library", &text);
    let error = netlist_check::load(&path, None).unwrap_err();
    assert!(error.contains("name the subckt"), "{error}");
    let error = netlist_check::load(&path, Some("nand")).unwrap_err();
    assert!(error.contains("no subckt `nand`"), "{error}");
    let design = netlist_check::load(&path, Some("inv")).unwrap();
    assert_eq!(design.cells.len(), 1);
    assert_eq!(&*design.cell(design.root).name, "inv");
    assert_eq!(design.cell(design.root).devices.len(), 2);
}

#[test]
fn lines_that_are_left_out_are_counted() {
    let text = "* left out\ne1 out 0 in 0 2\nx1 a b nowhere\nr1 in 0 1k\n.end\n";
    let design = design("left_out", text);
    assert_eq!(design.cell(design.root).devices.len(), 1);
    assert!(
        design.notes[0].starts_with("2 lines are left out"),
        "{:?}",
        design.notes
    );
}
