//! The expanded totals of the summary and the copies and `X` lines of each
//! definition: against the `Circuit Statistics` of HSPICE's listings, on a
//! bare netlist and with `top=`, and the notes when a total cannot be given.

use crate::common::{all_page, expected, load, load_text, repo, with_code};
use crate::{copies, expanded, info, load_top, row, rows};
use netlist_query::{LoadOptions, Netlist, QueryError};

#[test]
fn golden_hier_counts() {
    let net = load(repo("golden/cases/hier_counts/deck.sp"));
    let want = expected("hier_counts");
    for (def, n) in want["extra"]["marker_counts"].as_object().unwrap() {
        assert_eq!(copies(&net, def), n.as_u64(), "copies of {def}");
    }
    assert_eq!(copies(&net, "unused"), Some(0));
    assert_eq!(row(&net, "unused").x_lines, Some(0));
    // `leaf` is called by xl1, xl2, xl3 in `mid` and xl0 in `blk`
    assert_eq!(row(&net, "leaf").x_lines, Some(4));
    assert_eq!(row(&net, "mid").x_lines, Some(3));
    assert_eq!(row(&net, "blk").x_lines, Some(2));
    let totals = &want["totals"];
    assert_eq!(
        expanded(&net, "resistor"),
        totals["resistors"].as_u64().unwrap()
    );
    assert_eq!(
        expanded(&net, "capacitor"),
        totals["capacitors"].as_u64().unwrap()
    );
    assert_eq!(
        expanded(&net, "mosfet"),
        totals["mosfets"].as_u64().unwrap()
    );
    assert_eq!(expanded(&net, "vsource"), 1);
    let s = net.summary();
    assert_eq!(s.expanded_instances, totals["subckt_instances"].as_u64());
    assert_eq!(s.expanded_note, None);
    // `m=2` is reported, never multiplied into the copies
    let xm2 = info(&net, "x1.xm2");
    assert!(
        xm2.params.iter().any(|p| p.name == "m" && p.text == "2"),
        "{xm2:?}"
    );
    let refs = net.instances_of("mid", &all_page()).unwrap();
    let xm2 = refs.items.iter().find(|r| r.instance == "xm2").unwrap();
    assert_eq!(xm2.m.as_deref(), Some("2"));
    assert_eq!(xm2.copies, Some(2), "two `blk` copies, m not multiplied");
}

/// The element counts of the `Circuit Statistics` of the first job in the
/// listing of `case`, by the loader's type name (`k` for `# mutual_inds`,
/// `e` for `# vcvs`, ...); `None` when the listing has none (the `sim_dspf`
/// flow of `dspf_backannot`).
fn listing_counts(case: &str) -> Option<Vec<(&'static str, u64)>> {
    const TYPES: [(&str, &str); 21] = [
        ("resistors", "resistor"),
        ("capacitors", "capacitor"),
        ("inductors", "inductor"),
        ("mutual_inds", "k"),
        ("vccs", "g"),
        ("vcvs", "e"),
        ("cccs", "f"),
        ("ccvs", "h"),
        ("volt_srcs", "vsource"),
        ("curr_srcs", "isource"),
        ("diodes", "diode"),
        ("bjts", "bjt"),
        ("jfets", "j"),
        ("mosfets", "mosfet"),
        ("U elements", "u"),
        ("T elements", "t"),
        ("W elements", "w"),
        ("B elements", "b"),
        ("S elements", "s"),
        ("P elements", "p"),
        ("N elements", "n"),
    ];
    let text = std::fs::read_to_string(repo(&format!("golden/cases/{case}/hspice.lis"))).unwrap();
    let lines: Vec<&str> = text.lines().collect();
    let start = lines
        .iter()
        .position(|l| l.contains("Circuit Statistics"))?;
    let mut counts = Vec::new();
    for line in &lines[start + 1..(start + 12).min(lines.len())] {
        for part in line.split('#').skip(1) {
            let Some((key, value)) = part.split_once('=') else {
                continue;
            };
            if let Some(&(_, kind)) = TYPES.iter().find(|t| t.0 == key.trim()) {
                counts.push((kind, value.trim().parse().unwrap()));
            }
        }
    }
    assert_eq!(counts.len(), TYPES.len(), "{case}: {counts:?}");
    Some(counts)
}

#[test]
fn golden_totals_all_cases() {
    // every case HSPICE ran: the expanded totals of the first run equal the
    // `Circuit Statistics` of the listing, for every element type (the
    // letters the parser does not read by their letter name). The loader
    // skips a statement that HSPICE counts in these cases, with an error
    // diagnostic that the summary notes.
    let skipped_with_error = ["cap_value_model"];
    // an `X` line calls a subckt that a `.prot` region defines: the loader
    // does not read the region, so the totals are a lower bound, with a
    // summary note
    let protected_lower_bound = ["prot_subckt"];
    let mut checked = 0;
    for entry in std::fs::read_dir(repo("golden/cases")).unwrap() {
        let dir = entry.unwrap().path();
        let case = dir.file_name().unwrap().to_str().unwrap().to_owned();
        let want = expected(&case);
        if want["extra"].get("rejected").is_some() {
            continue;
        }
        let net = Netlist::load(&LoadOptions::new(dir.join("deck.sp"))).unwrap();
        let s = net.summary();
        if skipped_with_error.contains(&case.as_str()) {
            assert!(s.errors > 0, "{case}");
            assert!(
                s.expanded_note
                    .as_deref()
                    .is_some_and(|n| n.contains("error")),
                "{case}: {s:?}"
            );
            continue;
        }
        let mut got = s
            .expanded_devices
            .clone()
            .unwrap_or_else(|| panic!("{case}: no totals: {:?}", s.expanded_note));
        if protected_lower_bound.contains(&case.as_str()) {
            let note = s.expanded_note.as_deref().unwrap_or_default();
            assert!(
                note.contains("lower bound") && note.contains(".prot"),
                "{case}: {note}"
            );
            for (kind, n) in listing_counts(&case).unwrap() {
                assert!(
                    got.get(kind).copied().unwrap_or(0) <= n,
                    "{case}: {kind} ({got:?})"
                );
            }
            continue;
        }
        // HSPICE counts the parasitic R and C of an included DSPF
        // (`dspf_included`); the summary gives them apart
        for (kind, n) in s.expanded_parasitics.clone().unwrap_or_default() {
            *got.entry(kind).or_default() += n;
        }
        let totals = &want["totals"];
        for (key, kind) in [
            ("resistors", "resistor"),
            ("capacitors", "capacitor"),
            ("mosfets", "mosfet"),
        ] {
            let Some(n) = totals[key].as_u64() else {
                continue;
            };
            // `dspf_backannot`: the totals are those of the pre-layout deck
            assert_eq!(
                got.get(kind).copied().unwrap_or(0),
                n,
                "{case}: {kind} ({got:?})"
            );
        }
        if let Some(n) = totals["subckt_instances"].as_u64() {
            assert_eq!(s.expanded_instances, Some(n), "{case}: instances");
        }
        if let Some(counts) = listing_counts(&case) {
            for (kind, n) in counts {
                assert_eq!(
                    got.get(kind).copied().unwrap_or(0),
                    n,
                    "{case}: {kind} ({got:?})"
                );
            }
        }
        checked += 1;
    }
    assert!(checked > 75, "{checked} cases");
}

#[test]
fn golden_hier_empty_kinds() {
    // empty subckts, a subckt with only a `.param`, and every element
    // type that HSPICE counts, under an `m=2` instance too
    let net = load(repo("golden/cases/hier_empty_kinds/deck.sp"));
    let counts = listing_counts("hier_empty_kinds").unwrap();
    for (kind, n) in counts {
        assert_eq!(expanded(&net, kind), n, "{kind}");
    }
    assert_eq!(expanded(&net, "k"), 2);
    assert_eq!(expanded(&net, "e"), 2);
    assert_eq!(expanded(&net, "vsource"), 3);
    assert_eq!(copies(&net, "empty"), Some(2));
    assert_eq!(copies(&net, "kinds"), Some(2));
    let want = expected("hier_empty_kinds");
    assert_eq!(
        net.summary().expanded_instances,
        want["totals"]["subckt_instances"].as_u64()
    );
    assert_eq!(net.summary().expanded_note, None);
}

#[test]
fn bare_netlist_no_root() {
    let path = repo("tests/decks/asap7_extracted.sp");
    let net = load(&path);
    let all = rows(&net);
    assert_eq!(all.len(), 3);
    for r in &all {
        assert_eq!(r.copies, None, "{r:?}");
        assert_eq!(r.copies_note.as_deref(), Some("no top-level instances"));
    }
    // x_lines work without a root
    assert_eq!(row(&net, "PM_INVx1_ASAP7_75t_R%A").x_lines, Some(1));
    assert_eq!(row(&net, "PM_INVx1_ASAP7_75t_R%Y").x_lines, Some(1));
    let s = net.summary();
    assert_eq!(s.expanded_devices, None);
    assert_eq!(s.expanded_instances, None);
    assert_eq!(s.expanded_note.as_deref(), Some("no top-level instances"));
    // instance paths need a root
    assert!(matches!(
        net.element_info("m0"),
        Err(QueryError::BadArgument(_))
    ));

    // `top=` the first subckt
    let net = load_top(&path, "PM_INVx1_ASAP7_75t_R%A");
    assert_eq!(copies(&net, "PM_INVx1_ASAP7_75t_R%A"), Some(1));
    assert_eq!(copies(&net, "PM_INVx1_ASAP7_75t_R%Y"), Some(0));
    assert_eq!(copies(&net, "INVx1_ASAP7_75t_R"), Some(0));
    assert_eq!(expanded(&net, "capacitor"), 8);
    assert_eq!(net.summary().expanded_instances, Some(0));
    assert_eq!(info(&net, "c1").def, "PM_INVx1_ASAP7_75t_R%A");
    // `top=` the cell
    let net = load_top(&path, "invx1_asap7_75t_r");
    assert_eq!(copies(&net, "PM_INVx1_ASAP7_75t_R%A"), Some(1));
    assert_eq!(copies(&net, "PM_INVx1_ASAP7_75t_R%Y"), Some(1));
    assert_eq!(expanded(&net, "mosfet"), 2);
    assert_eq!(net.summary().expanded_instances, Some(2));
    let x = info(&net, "x_pm_invx1_asap7_75t_r%y");
    assert_eq!(x.binds_to.as_deref(), Some("PM_INVx1_ASAP7_75t_R%Y"));
    let pins: Vec<(&str, &str)> = x
        .pins
        .iter()
        .map(|p| (p.role.as_str(), p.net.as_str()))
        .collect();
    assert_eq!(
        pins,
        [
            ("vss", "vss"),
            ("17", "Y"),
            ("13", "N_M0_d"),
            ("25", "N_M1_d"),
            ("11", "N_Y_11"),
            ("8", "N_Y_8"),
            ("7", "N_Y_7"),
        ]
    );
    assert_eq!(
        info(&net, "x_pm_invx1_asap7_75t_r%y.r1").def,
        "PM_INVx1_ASAP7_75t_R%Y"
    );
}

#[test]
fn protected_region_noted_in_totals() {
    // the elements inside `.prot`/`.unprot` are not parsed, so the totals
    // miss them: the note says so
    let (_deck, net) = load_text(
        "prot",
        "* t\n.subckt cell a\nr1 a 0 1\n.prot\nr2 a 0 2\nr3 a 0 3\n.unprot\n.ends\nx1 1 cell\n",
    );
    assert_eq!(with_code(&net, "protected_region").len(), 1);
    assert_eq!(expanded(&net, "resistor"), 1);
    let note = net.summary().expanded_note.unwrap_or_default();
    assert!(note.contains("protected_region"), "{note}");
}

#[test]
fn overflow_note() {
    // l0 calls l1 twice, l1 calls l2 twice, ...: l64 has 2^64 copies
    let mut text = String::from("* t\n");
    for k in 0..64 {
        text.push_str(&format!(
            ".subckt l{k} p\nxa p l{n}\nxb p l{n}\n.ends\n",
            n = k + 1
        ));
    }
    text.push_str(".subckt l64 p\nr1 p 0 1\n.ends\nx0 1 l0\n");
    let (_deck, net) = load_text("overflow", &text);
    assert_eq!(copies(&net, "l63"), Some(1 << 63));
    let r = row(&net, "l64");
    assert_eq!(r.copies, None);
    assert_eq!(r.copies_note.as_deref(), Some("overflow"));
    let s = net.summary();
    assert_eq!(s.expanded_devices, None);
    assert!(
        s.expanded_note
            .as_deref()
            .is_some_and(|n| n.contains("overflow"))
    );
    assert!(with_code(&net, "subckt_cycle").is_empty());
}

#[test]
fn deep_and_wide_hierarchies_are_linear() {
    // a chain of 20k definitions (no recursion in the analysis) and a
    // definition with 20k X lines
    let n = 20_000;
    let mut text = String::from("* t\n");
    for k in 0..n {
        text.push_str(&format!(
            ".subckt c{k} p\nxn p c{}\nr1 p 0 1\n.ends\n",
            k + 1
        ));
    }
    text.push_str(&format!(".subckt c{n} p\nr1 p 0 1\n.ends\n"));
    text.push_str(".subckt wide p\n");
    for k in 0..n {
        text.push_str(&format!("x{k} p c{n}\n"));
    }
    text.push_str(".ends\nx0 1 c0\nxw 1 wide\n");
    let t = std::time::Instant::now();
    let (_deck, net) = load_text("deep_wide", &text);
    let dt = t.elapsed();
    // the walk goes no deeper than 256 levels of instances: the copies of
    // the end of the chain are not known
    assert_eq!(copies(&net, &format!("c{n}")), None);
    assert_eq!(with_code(&net, "hierarchy_too_deep").len(), 1);
    assert_eq!(copies(&net, "wide"), Some(1));
    // the paths stop there too (the engine's PathFinder): the answer is
    // the reason, at once
    let deep = format!("x0{}.r1", ".xn".repeat(n));
    let t = std::time::Instant::now();
    match net.element_info(&deep) {
        Err(QueryError::BadArgument(msg)) => {
            assert!(msg.contains("below 256 levels of instances"), "{msg}")
        }
        other => panic!("{other:?}"),
    }
    assert!(t.elapsed().as_secs() < 5, "{:?}", t.elapsed());
    let shallow = format!("x0{}.r1", ".xn".repeat(200));
    assert_eq!(info(&net, &shallow).def, "c200");
    assert!(dt.as_secs() < 20, "{dt:?}");
}
