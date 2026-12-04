//! The cost of the reads again: the physical view of a net looks at each
//! held line of its block a bounded number of times.

use crate::{
    LoadOptions, NetView, Netlist, Page,
    dspf::{format::LOOKED_AT, found_def},
    names::FxSet,
};
use std::path::PathBuf;

/// A deck that includes a DSPF of one net `A` whose block is a chain of
/// `n` parasitic resistors, each with a `+` line and a comment after it
/// (so `3n + 2` lines of the block are held: its `*|NET` line and its
/// `*|P` record, then the three lines of each resistor), and an instance
/// of it, in a directory for test `test`.
fn chain_deck(test: &str, n: usize) -> (PathBuf, PathBuf) {
    let dir = std::env::temp_dir().join(format!("dspf-{test}-{n}-{}", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    let mut dspf = String::from(
        "*|DSPF 1.5\n*|GROUND_NET VSS\n.SUBCKT big A VSS\n*|NET A 1e-15\n*|P (A I 0 0 0)\n",
    );
    for k in 0..n {
        let a = if k == 0 {
            "A".to_owned()
        } else {
            format!("A:{k}")
        };
        dspf.push_str(&format!("R{k} {a} A:{}\n+ 1.5\n* a comment\n", k + 1));
    }
    dspf.push_str(".ENDS\n");
    std::fs::write(dir.join("big.dspf"), dspf).unwrap();
    let main = dir.join("main.sp");
    std::fs::write(&main, "* t\n.include 'big.dspf'\nx1 a 0 big\n.end\n").unwrap();
    (dir, main)
}

/// The held lines that `f` looks at on this thread.
fn work<T>(f: impl FnOnce() -> T) -> (T, u64) {
    LOOKED_AT.with(|c| c.set(0));
    let v = f();
    (v, LOOKED_AT.with(std::cell::Cell::get))
}

/// The physical view of a net reads the statement of each parasitic line
/// of its block: the lookup of a statement is constant (its line is noted
/// where it is held), so the view looks at each held line at most twice,
/// and 4 times the lines cost 4 times the work. A search of the held lines
/// from the start of the block for each statement made this quadratic:
/// about 4·10¹⁰ steps for the 200,000 parasitics here (minutes, where this
/// takes a fraction of a second).
#[test]
fn physical_view_is_linear() {
    let mut works = Vec::new();
    for n in [50_000, 200_000] {
        let (dir, main) = chain_deck("physical", n);
        let net = Netlist::load(&LoadOptions::new(main)).unwrap();
        let page = Page {
            limit: 1,
            cursor: None,
        };
        let (info, w) = work(|| net.net_info("x1", "a", NetView::Physical, &page).unwrap());
        // each resistor has its two pins on the net
        assert_eq!(info.total, 2 * n, "{n}");
        assert_eq!(info.connections.items[0].element, "R0");
        let held = 3 * n as u64 + 2;
        assert!(w <= 2 * held, "{n} parasitics: {w} held lines looked at");
        assert!(w >= n as u64, "{n} parasitics: {w} held lines looked at");
        works.push(w);
        std::fs::remove_dir_all(&dir).unwrap();
    }
    let ratio = works[1] as f64 / works[0] as f64;
    assert!(ratio < 4.5, "work {works:?} (ratio {ratio})");
}

/// The other reads use the same lookup: the parasitic pins on a set of
/// nodes, what the parasitic lines say of a node, and a parasitic element
/// by its name each look at each held line at most twice.
#[test]
fn node_and_name_reads_are_linear() {
    let n = 50_000;
    let (dir, main) = chain_deck("by_node", n);
    let net = Netlist::load(&LoadOptions::new(main)).unwrap();
    let def = found_def(&net, "big").unwrap();
    let bound = 2 * (3 * n as u64 + 2);
    let nodes: FxSet<Box<str>> = (1..=n).map(|k| format!("a:{k}").into()).collect();
    let (pins, w) = work(|| net.parasitic_pins(def, &nodes).unwrap());
    assert_eq!(pins.len(), 2 * n - 1);
    assert!(w <= bound, "parasitic_pins: {w}");
    let last = format!("A:{n}");
    let (facts, w) = work(|| net.node_facts(def, &last).unwrap());
    assert_eq!(facts.spelled.as_deref(), Some(last.as_str()));
    assert!(w <= bound, "node_facts: {w}");
    let (named, w) = work(|| net.parasitic_named(def, &format!("r{}", n - 1)).unwrap());
    assert!(matches!(named, super::Named::Found(_)));
    assert!(w <= bound, "parasitic_named: {w}");
    std::fs::remove_dir_all(&dir).unwrap();
}
