//! The checks of element and `X` lines on instance paths that HSPICE rejects:
//! `m` <= 0, two lines with one name, and a node count that is not the port
//! count; Warnings only in definitions that no instance path reaches.

use crate::common::{all_diags, all_page, expected, load, load_text, repo, with_code};
use crate::{expanded, info, problems};
use netlist_query::{Level, Page, QueryError};

#[test]
fn golden_m_not_positive() {
    // HSPICE rejects an element or `X` line with `m` <= 0 on an instance
    // path: "Multiplication factor(M) for the element x1.x1 cannot be < or
    // = zero"
    for (case, lines) in [
        ("hier_m_zero", &[6, 9][..]),
        ("hier_m_negative", &[6][..]),
        // the top level first, as HSPICE lists them
        ("elem_m_zero", &[8, 3][..]),
        ("elem_m_negative", &[8, 3][..]),
    ] {
        let want = expected(case);
        let rejected = want["extra"]["rejected"].as_str().unwrap();
        assert!(
            rejected.contains("Multiplication factor(M)"),
            "{case}: {rejected}"
        );
        let net = load(repo(&format!("golden/cases/{case}/deck.sp")));
        let ms = with_code(&net, "m_not_positive");
        let got: Vec<u32> = ms.iter().map(|d| d.loc.as_ref().unwrap().line).collect();
        assert_eq!(got, lines, "{case}: {ms:#?}");
        assert!(ms.iter().all(|d| d.level == Level::Error), "{case}");
        assert!(
            ms.iter().all(|d| d.message.contains("HSPICE rejects")),
            "{case}: {ms:#?}"
        );
        let s = net.summary();
        assert_eq!(s.errors, lines.len(), "{case}: {:#?}", all_diags(&net));
        assert!(
            s.expanded_note
                .as_deref()
                .is_some_and(|n| n.contains("m_not_positive")),
            "{case}: {s:?}"
        );
    }
    let net = load(repo("golden/cases/hier_m_zero/deck.sp"));
    let refs = net.instances_of("cell", &all_page()).unwrap();
    let x1 = refs.items.iter().find(|r| r.instance == "x1").unwrap();
    assert_eq!(x1.m.as_deref(), Some("0"));
    assert!(
        x1.caveats.iter().any(|c| c.contains("m_not_positive")),
        "{x1:?}"
    );
    let x2 = refs.items.iter().find(|r| r.instance == "x2").unwrap();
    assert!(x2.caveats.is_empty(), "{x2:?}");
    assert!(
        info(&net, "x1.rc")
            .caveats
            .iter()
            .any(|c| c.contains("`x1` has `m=0`")),
        "{:?}",
        info(&net, "x1.rc").caveats
    );
    // the sign stays in the message
    let net = load(repo("golden/cases/elem_m_negative/deck.sp"));
    let ms = with_code(&net, "m_not_positive");
    assert!(ms[0].message.contains("`m=-1`"), "{}", ms[0].message);
    assert!(ms[1].message.contains("`m=-0.5`"), "{}", ms[1].message);
}

#[test]
fn golden_elem_m_zero_unused() {
    // `m=0` on lines of a subckt with no instances: HSPICE runs the deck,
    // so the loader gives Warnings only
    let net = load(repo("golden/cases/elem_m_zero_unused/deck.sp"));
    let s = net.summary();
    assert_eq!(s.errors, 0, "{:#?}", all_diags(&net));
    let ms = with_code(&net, "m_not_positive");
    let got: Vec<(Level, u32)> = ms
        .iter()
        .map(|d| (d.level, d.loc.as_ref().unwrap().line))
        .collect();
    assert_eq!(got, [(Level::Warning, 6), (Level::Warning, 7)]);
    assert!(
        ms[0].message.contains("elem_m_zero_unused"),
        "{}",
        ms[0].message
    );
    let want = expected("elem_m_zero_unused");
    assert_eq!(
        expanded(&net, "resistor"),
        want["totals"]["resistors"].as_u64().unwrap()
    );
    assert_eq!(s.expanded_note, None);
    // a positive `m`, and an `m` expression (not evaluated here), give none
    let (_deck, net) = load_text(
        "m_fine",
        "* t\n.param mz=0\n.subckt c a\nr1 a 0 1 m=2\n.ends\nx1 1 c m=mz\nx2 1 c m=0.5\nr2 1 0 1 m='1-1'\n",
    );
    assert!(with_code(&net, "m_not_positive").is_empty());
    // a number in quotes, with a sign, is checked
    let (_deck, net) = load_text(
        "m_quoted",
        "* t\n.subckt c a\nr1 a 0 1\n.ends\nx1 1 c m='0'\nc1 1 0 1p m=+0\n",
    );
    let lines: Vec<u32> = with_code(&net, "m_not_positive")
        .iter()
        .map(|d| d.loc.as_ref().unwrap().line)
        .collect();
    assert_eq!(lines, [5, 6]);
}

/// One name in two branches of one `.if` block is no duplicate: an instance
/// reads one branch. HSPICE runs such a macro (golden/NOTES.md, the `.if`
/// macro that has `M0` in each branch). A name in a branch and outside the
/// block is a Warning: an instance that reads the branch reads both lines.
#[test]
fn duplicate_in_if_branches_is_a_warning() {
    let (_d, net) = load_text(
        "dup_if",
        "* t\n.model n nmos level=54\n.subckt mac d g s b ll=1u\n.if (ll<4u)\n\
         M0 d g s b n l=ll w=1u\n.else\nM0 d g s b n l='ll*2' w=1u\n.endif\n.ends\n\
         X0 d g s 0 mac ll=5u\nV1 d 0 1\n.end\n",
    );
    assert_eq!(net.summary().errors, 0, "{:#?}", all_diags(&net));
    assert!(with_code(&net, "duplicate_element").is_empty());
    let m0 = info(&net, "x0.m0");
    assert!(
        m0.caveats.iter().all(|c| !c.contains("HSPICE rejects")),
        "{:?}",
        m0.caveats
    );
    let (_d, net) = load_text(
        "dup_if_outside",
        "* t\n.model n nmos level=54\n.subckt mac d g s b ll=1u\nM0 d g s b n l=ll w=1u\n\
         .if (ll<4u)\nM0 d g s b n l=ll w=1u\n.endif\n.ends\nX0 d g s 0 mac ll=5u\n",
    );
    assert_eq!(net.summary().errors, 0, "{:#?}", all_diags(&net));
    let ds = with_code(&net, "duplicate_element");
    assert_eq!(ds.len(), 1, "{ds:#?}");
    assert_eq!(ds[0].level, Level::Warning);
    assert!(
        ds[0].message.contains("in an `.if` branch"),
        "{}",
        ds[0].message
    );
}

#[test]
fn golden_duplicate_element() {
    // two element or `X` lines with one name in one definition on an
    // instance path: HSPICE rejects the deck ("attempts to redefine")
    for (case, lines) in [
        ("hier_dup_instance", &[17, 11][..]),
        ("hier_dup_instance_sub", &[11][..]),
        ("elem_dup_name", &[4][..]),
        ("elem_dup_name_sub", &[4][..]),
    ] {
        let want = expected(case);
        let rejected = want["extra"]["rejected"].as_str().unwrap();
        assert!(
            rejected.contains("attempts to redefine"),
            "{case}: {rejected}"
        );
        let net = load(repo(&format!("golden/cases/{case}/deck.sp")));
        let ds = with_code(&net, "duplicate_element");
        let got: Vec<u32> = ds.iter().map(|d| d.loc.as_ref().unwrap().line).collect();
        assert_eq!(got, lines, "{case}: {ds:#?}");
        assert!(ds.iter().all(|d| d.level == Level::Error), "{case}");
        assert!(
            ds.iter().all(|d| d.message.contains("HSPICE rejects")),
            "{case}: {ds:#?}"
        );
        let s = net.summary();
        assert_eq!(s.errors, lines.len(), "{case}: {:#?}", all_diags(&net));
        assert!(
            s.expanded_note
                .as_deref()
                .is_some_and(|n| n.contains("duplicate_element")),
            "{case}: {s:?}"
        );
    }
    // the first line is used, with a caveat
    let net = load(repo("golden/cases/hier_dup_instance/deck.sp"));
    let x1 = info(&net, "x1");
    assert_eq!(x1.binds_to.as_deref(), Some("wrap"));
    assert!(
        x1.caveats.iter().any(|c| c.contains("duplicate_element")),
        "{x1:?}"
    );
    let rc = info(&net, "x1.xq.rc");
    assert_eq!(rc.def, "cell");
    // `x1` and `xq` both name two lines: one caveat, with the count
    // (one caveat for each kind)
    let dup_caveats: Vec<&String> = rc
        .caveats
        .iter()
        .filter(|c| c.contains("duplicate_element"))
        .collect();
    assert_eq!(dup_caveats.len(), 1, "{:?}", rc.caveats);
    assert!(dup_caveats[0].contains("1 more name"), "{}", dup_caveats[0]);
    assert!(info(&net, "rt1").caveats.is_empty());
    // short messages (one per line of a file included twice)
    let ds = with_code(&net, "duplicate_element");
    assert!(ds[0].message.contains("line 15"), "{}", ds[0].message);
    assert!(ds.iter().all(|d| d.message.len() <= 100), "{ds:#?}");
    // `instances_of` and `subckt_info` say so too: `wrap` has two `xq`
    // (the second calls `cell3`), and the top level two `x1`
    let lines = net.instances_of("cell3", &all_page()).unwrap().items;
    let at: Vec<(&str, &str, u32)> = lines
        .iter()
        .map(|l| (l.parent.as_str(), l.instance.as_str(), l.loc.line))
        .collect();
    assert_eq!(at, [("(top level)", "x1", 17), ("wrap", "xq", 11)]);
    assert!(
        lines
            .iter()
            .all(|l| l.caveats.iter().any(|c| c.contains("duplicate_element"))),
        "{lines:#?}"
    );
    let wrap = net.subckt_info("wrap", &Page::default()).unwrap();
    assert!(
        wrap.caveats.iter().any(|c| c.contains("duplicate_element")),
        "{:?}",
        wrap.caveats
    );
    let cell = net.subckt_info("cell", &Page::default()).unwrap();
    assert!(cell.caveats.is_empty(), "{:?}", cell.caveats);
}

#[test]
fn golden_duplicate_element_unused() {
    // the same lines in a subckt with no instances: HSPICE runs the deck,
    // so the loader gives Warnings only
    for case in ["hier_dup_instance_unused", "elem_dup_name_unused"] {
        let net = load(repo(&format!("golden/cases/{case}/deck.sp")));
        let s = net.summary();
        assert_eq!(s.errors, 0, "{case}: {:#?}", all_diags(&net));
        let ds = with_code(&net, "duplicate_element");
        let got: Vec<(Level, u32)> = ds
            .iter()
            .map(|d| (d.level, d.loc.as_ref().unwrap().line))
            .collect();
        assert_eq!(got, [(Level::Warning, 7)], "{case}");
        assert!(
            ds[0]
                .message
                .contains("no instance path reaches it, so HSPICE runs the deck"),
            "{}",
            ds[0].message
        );
        assert!(ds[0].message.len() <= 100, "{}", ds[0].message);
        assert_eq!(s.expanded_note, None, "{case}");
        let want = expected(case);
        assert_eq!(
            expanded(&net, "resistor"),
            want["totals"]["resistors"].as_u64().unwrap()
        );
    }
}

#[test]
fn golden_port_count_mismatch() {
    // an `X` line whose node count is not the port count of its subckt:
    // HSPICE rejects the deck on an instance path ("Number of nodes
    // mismatch between instance "x1" and subcircuit "cell"")
    for (case, line, path) in [
        ("hier_port_more", 6, "x1.rc"),
        ("hier_port_fewer", 7, "x1.xc.rc"),
        // one `X` line, two bindings (dynamic lookup): only `outer2>only`
        // (3 ports) under `x2` mismatches
        ("hier_port_dynamic", 3, "x2.xt.xn.ro"),
        // `params:` is a port: `cell a b params: w=1` has 3
        ("hier_port_params_colon", 17, "x1.rc"),
    ] {
        let want = expected(case);
        let rejected = want["extra"]["rejected"].as_str().unwrap();
        assert!(
            rejected.contains(&format!("(deck.sp:{line}) Number of nodes mismatch")),
            "{case}: {rejected}"
        );
        let net = load(repo(&format!("golden/cases/{case}/deck.sp")));
        let ds = with_code(&net, "port_count_mismatch");
        let got: Vec<(Level, u32)> = ds
            .iter()
            .map(|d| (d.level, d.loc.as_ref().unwrap().line))
            .collect();
        assert_eq!(got, [(Level::Error, line)], "{case}: {ds:#?}");
        assert!(
            ds[0].message.contains("HSPICE rejects"),
            "{}",
            ds[0].message
        );
        if case == "hier_port_dynamic" {
            assert!(ds[0].message.contains("`outer2>only`"), "{}", ds[0].message);
            assert!(
                info(&net, "x1.xt.xn.ro")
                    .caveats
                    .iter()
                    .all(|c| !c.contains("port_count_mismatch")),
                "x1's binding has 2 ports"
            );
        }
        let s = net.summary();
        assert_eq!(s.errors, 1, "{case}: {:#?}", all_diags(&net));
        assert!(
            s.expanded_note
                .as_deref()
                .is_some_and(|n| n.contains("port_count_mismatch")),
            "{case}: {s:?}"
        );
        // the line makes no instance (hier/instance.h): the paths below it
        // stop, with the reason
        match net.element_info(path) {
            Err(QueryError::BadArgument(msg)) => {
                assert!(msg.contains("port_count_mismatch"), "{case}: {msg}")
            }
            other => panic!("{case}: {other:?}"),
        }
    }
    // in a subckt that no instance path reaches, HSPICE runs the deck with
    // no warning (`hier_port_unused`): a Warning for each line
    let case = "hier_port_unused";
    let net = load(repo(&format!("golden/cases/{case}/deck.sp")));
    let ds = with_code(&net, "port_count_mismatch");
    let got: Vec<(Level, u32)> = ds
        .iter()
        .map(|d| (d.level, d.loc.as_ref().unwrap().line))
        .collect();
    assert_eq!(got, [(Level::Warning, 6), (Level::Warning, 7)], "{ds:#?}");
    let s = net.summary();
    assert_eq!(
        (s.errors, s.expanded_note),
        (0, None),
        "{:#?}",
        all_diags(&net)
    );
    assert_eq!(
        expanded(&net, "resistor"),
        expected(case)["totals"]["resistors"].as_u64().unwrap()
    );
}

#[test]
fn golden_hier_port_forms() {
    // node counts equal to the port counts in other written forms: HSPICE
    // runs the deck. `params:` in a `.subckt` header is a port: `cell a b
    // params: w=1` has 3 ports (with 2 nodes, `hier_port_params_colon` is
    // rejected)
    let case = "hier_port_forms";
    let net = load(repo(&format!("golden/cases/{case}/deck.sp")));
    assert!(problems(&net).is_empty(), "{:#?}", problems(&net));
    assert!(with_code(&net, "port_count_mismatch").is_empty());
    let cell = net.subckt_info("cell", &Page::default()).unwrap();
    assert_eq!(cell.ports.len(), 3, "{:?}", cell.ports);
    assert_eq!(cell.ports[2].to_ascii_lowercase(), "params:");
    assert_eq!(
        net.subckt_info("cell3", &Page::default())
            .unwrap()
            .ports
            .len(),
        3
    );
    assert_eq!(info(&net, "x4").pins.len(), 3);
    assert_eq!(info(&net, "x5.rm").def, "mac");
}
