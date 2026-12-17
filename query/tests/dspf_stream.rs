//! A DSPF read as a stream: the answers that read its blocks again, and a
//! file that changed since the load.

mod common;
use common::{all_page, load, repo, write_deck};

use netlist_query::{NetView, QueryError};

const MAIN: &str = "* t\n.include 'inv.dspf'\n.model nch nmos level=1\n.model pch pmos level=1\nxi in out vdd 0 inv\nvdd vdd 0 1\nvin in 0 0.5\n.end\n";

fn inv_dspf() -> String {
    std::fs::read_to_string(repo("golden/cases/dspf_backannot/inv.dspf")).unwrap()
}

#[test]
fn dspf_parasitic_lines_read_again() {
    let deck = write_deck(
        "stream_again",
        &[("main.sp", MAIN), ("inv.dspf", &inv_dspf())],
    );
    let net = load(&deck.main);
    // a parasitic element: its line, read from the file
    let r2 = net.element_info("xi.r2").unwrap();
    assert_eq!((r2.kind.as_str(), r2.loc.line), ("resistor", 14));
    assert!(r2.loc.file.ends_with("inv.dspf"), "{}", r2.loc.file);
    let nets: Vec<&str> = r2.pins.iter().map(|p| p.net.as_str()).collect();
    assert_eq!(nets, ["A:1", "MN1:G"]);
    let v = net.resolve_element("xi.r2").unwrap();
    assert_eq!(v.params[0].value, Some(5.0));
    // the text of the definition is the file's, with its parasitic lines
    let text = net.subckt_text("inv", &all_page()).unwrap();
    assert!(text.lines.items.iter().any(|l| l == "R2 A:1 MN1:G 5"));
    assert_eq!(text.first_line, 7);
    // the diagnostics name the lines of the file
    let p = net
        .net_info("xi", "A", NetView::Physical, &all_page())
        .unwrap();
    assert_eq!(p.total, 10);
}

#[test]
fn dspf_changed_since_the_load() {
    let deck = write_deck(
        "stream_changed",
        &[("main.sp", MAIN), ("inv.dspf", &inv_dspf())],
    );
    let net = load(&deck.main);
    // the answers read the file at their first question: the physical view
    // reads its lines before the edit
    let a = net
        .net_info("xi", "A", NetView::Logical, &all_page())
        .unwrap();
    assert_eq!(a.parasitics.unwrap().r_count, 3);
    net.net_info("xi", "A", NetView::Physical, &all_page())
        .unwrap();
    net.element_info("xi").unwrap();
    std::fs::write(
        deck.dir.join("inv.dspf"),
        format!("{}* edited\n", inv_dspf()),
    )
    .unwrap();
    // what the first read kept still answers
    let a = net
        .net_info("xi", "A", NetView::Logical, &all_page())
        .unwrap();
    assert_eq!(a.parasitics.unwrap().r_count, 3);
    // the lines read before the edit answer no more
    let err = net
        .net_info("xi", "A", NetView::Physical, &all_page())
        .unwrap_err();
    assert!(
        matches!(&err, QueryError::SourceChanged(m) if m.contains("changed since the load")),
        "{err:?}"
    );
    assert!(matches!(
        net.element_info("xi.r1"),
        Err(QueryError::SourceChanged(_))
    ));
    // a file that is gone
    std::fs::remove_file(deck.dir.join("inv.dspf")).unwrap();
    assert!(matches!(
        net.subckt_text("inv", &all_page()),
        Err(QueryError::SourceChanged(_))
    ));
}

/// A `.option sim_dspf` file that fails in the middle of its read (here,
/// a run of lines that `\` joins with no end in 64 MiB) is a read error,
/// with its reason, not a file that is missing.
#[test]
fn dspf_read_failed_is_not_missing() {
    let pre = "* t\n.option sim_dspf=\"inv inv.dspf\"\n.subckt inv A Y VDD VSS\nMN1 Y A VSS VSS nch\n.ends\nxi in out vdd 0 inv\n.end\n";
    let line = format!("* {} \\\n", "x".repeat(1000));
    let tail = line.repeat((72 << 20) / line.len());
    let deck = write_deck(
        "stream_read_failed",
        &[
            ("pre.sp", pre),
            ("inv.dspf", &format!("{}{tail}", inv_dspf())),
        ],
    );
    let net = load(&deck.main);
    let diags = net.diagnostics(None, &all_page()).unwrap().items;
    let codes: Vec<&str> = diags.iter().map(|d| d.code).collect();
    assert!(codes.contains(&"dspf_read_failed"), "{codes:?}");
    assert!(!codes.contains(&"dspf_file_missing"), "{codes:?}");
}
