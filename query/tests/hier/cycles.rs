//! Call cycles and re-entry (a definition instantiated inside an instance of
//! itself): an Error on an instance path, as HSPICE rejects the deck, and a
//! Warning in definitions that no instance path reaches.

use crate::common::{all_diags, all_page, expected, load, load_text, repo, with_code};
use crate::{binds, copies, expanded, info, row};
use netlist_query::{Level, QueryError};

#[test]
fn cycle_reported() {
    let (_deck, net) = load_text(
        "cycle",
        "* t\n\
         .subckt a p\n\
         xb p b\n\
         .ends\n\
         .subckt b p\n\
         xa p a\n\
         xl p leaf\n\
         .ends\n\
         .subckt leaf p\n\
         r1 p 0 1\n\
         .ends\n\
         .subckt fine p\n\
         r1 p 0 1\n\
         .ends\n\
         x1 1 a\n\
         x2 1 fine\n",
    );
    let cycles = with_code(&net, "subckt_cycle");
    assert_eq!(cycles.len(), 1, "{:#?}", all_diags(&net));
    assert_eq!(cycles[0].level, Level::Error);
    assert!(
        cycles[0].message.contains("`a`") && cycles[0].message.contains("`b`"),
        "{}",
        cycles[0].message
    );
    assert!(
        cycles[0].message.contains("HSPICE rejects"),
        "{}",
        cycles[0].message
    );
    assert!(cycles[0].loc.is_some());
    for def in ["a", "b", "leaf"] {
        let r = row(&net, def);
        assert_eq!(r.copies, None, "{def}");
        assert!(
            r.copies_note
                .as_deref()
                .is_some_and(|n| n.contains("cycle")),
            "{r:?}"
        );
    }
    assert_eq!(copies(&net, "fine"), Some(1));
    let s = net.summary();
    assert_eq!(s.expanded_devices, None);
    assert!(
        s.expanded_note
            .as_deref()
            .is_some_and(|n| n.contains("cycle"))
    );
    // a self call
    let (_deck, net) = load_text("self_cycle", "* t\n.subckt s p\nxs p s\n.ends\nx1 1 s\n");
    assert_eq!(with_code(&net, "subckt_cycle").len(), 1);
    assert_eq!(copies(&net, "s"), None);
}

#[test]
fn unused_cycle_has_no_copies() {
    // a cycle that no instance reaches: reported as a Warning (HSPICE runs
    // such a deck: golden `hier_unused_cycle_unres`), and nothing expands
    let (_deck, net) = load_text(
        "unused_cycle",
        "* t\n.subckt a p\nxb p b\n.ends\n.subckt b p\nxa p a\n.ends\nr1 1 0 1\n",
    );
    let cycles = with_code(&net, "subckt_cycle");
    assert_eq!(cycles.len(), 1);
    assert_eq!(cycles[0].level, Level::Warning);
    assert_eq!(net.summary().errors, 0);
    assert_eq!(copies(&net, "a"), Some(0));
    assert_eq!(copies(&net, "b"), Some(0));
    assert_eq!(expanded(&net, "resistor"), 1);
}

#[test]
fn golden_hier_unused_cycle_unres() {
    // HSPICE runs the deck with no warning: an unused `loop` that calls
    // itself, and an unused `orphan` that calls an undefined name
    let net = load(repo("golden/cases/hier_unused_cycle_unres/deck.sp"));
    let s = net.summary();
    assert_eq!(s.errors, 0, "{:#?}", all_diags(&net));
    let cycles = with_code(&net, "subckt_cycle");
    assert_eq!(cycles.len(), 1);
    assert_eq!(cycles[0].level, Level::Warning);
    assert!(
        cycles[0].message.contains("HSPICE runs the deck"),
        "{}",
        cycles[0].message
    );
    let unres = with_code(&net, "unresolved_subckt");
    assert_eq!(unres.len(), 1);
    assert_eq!(unres[0].level, Level::Warning);
    assert!(
        unres[0].message.contains("`xq`") && unres[0].message.contains("`nosuch`"),
        "{}",
        unres[0].message
    );
    assert_eq!(copies(&net, "loop"), Some(0));
    assert_eq!(copies(&net, "orphan"), Some(0));
    assert_eq!(copies(&net, "used"), Some(1));
    assert_eq!(expanded(&net, "resistor"), 1);
    assert_eq!(s.expanded_instances, Some(1));
    assert_eq!(s.expanded_note, None);
}

#[test]
fn golden_hier_reentry() {
    // HSPICE rejects a definition instantiated inside an instance of
    // itself, also when the inner instance binds its `X` lines elsewhere
    // so that the expansion ends: `aa` -> `bb` -> `aa` -> `bb>bb` (`aa`
    // nests `zz`, which no line calls), and the same with `a` and `s`
    for (case, def) in [("hier_reentry", "aa"), ("hier_reentry_unscoped", "a")] {
        let want = expected(case);
        let rejected = want["extra"]["rejected"].as_str().unwrap();
        assert!(rejected.contains("defined recursively"), "{rejected}");
        let net = load(repo(&format!("golden/cases/{case}/deck.sp")));
        let cycles = with_code(&net, "subckt_cycle");
        assert_eq!(cycles.len(), 1, "{case}: {:#?}", all_diags(&net));
        assert_eq!(cycles[0].level, Level::Error);
        let inside = format!("calls subckt `{def}`, inside an instance of it");
        assert!(cycles[0].message.contains(&inside), "{}", cycles[0].message);
        assert_eq!(copies(&net, def), None, "{case}");
        assert!(
            row(&net, def)
                .copies_note
                .as_deref()
                .is_some_and(|n| n.contains("subckt_cycle")),
            "{case}"
        );
        let s = net.summary();
        assert!(s.errors >= 1, "{case}");
        assert_eq!(s.expanded_devices, None, "{case}");
        assert_eq!(s.expanded_instances, None, "{case}");
        assert!(
            s.expanded_note
                .as_deref()
                .is_some_and(|n| n.contains("subckt_cycle")),
            "{case}: {s:?}"
        );
    }
    let net = load(repo("golden/cases/hier_reentry/deck.sp"));
    let cycle = &with_code(&net, "subckt_cycle")[0];
    assert!(
        cycle.message.contains("`aa` (`xb`) -> `bb` (`xa`) -> `aa`"),
        "{}",
        cycle.message
    );
    assert_eq!(cycle.loc.as_ref().unwrap().line, 14);
    // the definitions in and below the cycle have no number; the walk does
    // not go into the inner `aa`, so no instance path reaches `bb>bb`
    assert_eq!(copies(&net, "bb"), None);
    assert_eq!(copies(&net, "bb>bb"), Some(0));
    assert_eq!(copies(&net, "aa>zz"), Some(0));
    // the paths stop at the line that re-enters, with the reason (design.md
    // decision "Hierarchy")
    match net.element_info("x1.xb.xa.xb.rn") {
        Err(QueryError::BadArgument(msg)) => {
            assert!(msg.contains("inside an instance of it"), "{msg}");
            assert!(msg.contains("subckt_cycle"), "{msg}");
        }
        other => panic!("{other:?}"),
    }
    // the instance line itself is in `aa`
    assert_eq!(info(&net, "x1.xb").def, "aa");
}

#[test]
fn reentry_in_unused_definition_is_a_warning() {
    // `a` -> `s` -> `a` -> `s>s` in a definition with no instances
    let (_deck, net) = load_text(
        "reentry_unused",
        "* t\n\
         .subckt a p\nxs p s\n.ends\n\
         .subckt s p\n.subckt s p\nr1 p 0 1\n.ends\nxa p a\n.ends\n\
         .subckt fine p\nr1 p 0 1\n.ends\n\
         x1 1 fine\n",
    );
    let cycles = with_code(&net, "subckt_cycle");
    assert_eq!(cycles.len(), 1, "{:#?}", all_diags(&net));
    assert_eq!(cycles[0].level, Level::Warning);
    assert_eq!(copies(&net, "a"), Some(0));
    assert_eq!(expanded(&net, "resistor"), 1);
    assert_eq!(net.summary().errors, 0);
}

#[test]
fn imagined_cycle_through_a_reached_definition_is_a_warning() {
    // the used `a` calls `b` (the top-level one on its instance path). The
    // unused `spare` nests a `b` that calls `a`, and calls `a`: in the
    // imagined instance of `spare`, `a` binds `b` to `spare>b`, a cycle.
    // HSPICE does not check it (no instance path reaches `spare`): a
    // Warning, and the answers about `a` keep its instance paths
    let (_deck, net) = load_text(
        "imagined_cycle",
        "* t\n\
         .subckt a p\nxb p b\n.ends\n\
         .subckt b p\nr1 p 0 1\n.ends\n\
         .subckt spare p\n.subckt b p\nxa p a\n.ends\nxs p a\n.ends\n\
         x1 1 a\n",
    );
    assert_eq!(net.summary().errors, 0, "{:#?}", all_diags(&net));
    let cycles = with_code(&net, "subckt_cycle");
    assert_eq!(cycles.len(), 1, "{cycles:#?}");
    assert_eq!(cycles[0].level, Level::Warning);
    assert!(
        cycles[0]
            .message
            .starts_with("`xa` in subckt `spare>b` calls subckt `a`, inside an instance of it"),
        "{}",
        cycles[0].message
    );
    let a = net.subckt_info("a", &all_page()).unwrap();
    assert_eq!(binds(&a.children[0]), ["b"]);
    assert_eq!(copies(&net, "a"), Some(1));
    assert_eq!(copies(&net, "b"), Some(1));
    // `x1`, and `xs` in `spare` and `xa` in `spare>b` (no instances)
    assert_eq!(row(&net, "a").x_lines, Some(3));
    assert_eq!(expanded(&net, "resistor"), 1);
}

#[test]
fn golden_hier_unused_nested() {
    // a used `outer` nests an unused `helper` that calls an undefined name,
    // or an unused `loop` that calls itself: HSPICE runs both decks with no
    // warning. The loader checks the nested definition inside an imagined
    // instance of `outer` and gives a Warning
    let net = load(repo("golden/cases/hier_unused_nested_unres/deck.sp"));
    assert_eq!(net.summary().errors, 0, "{:#?}", all_diags(&net));
    let unres = with_code(&net, "unresolved_subckt");
    assert_eq!(unres.len(), 1, "{unres:#?}");
    assert_eq!(unres[0].level, Level::Warning);
    let m = &unres[0].message;
    assert!(
        m.contains("`xq` in subckt `outer>helper`") && m.contains("`nosuch`"),
        "{m}"
    );
    assert!(
        m.contains("no visible definition where it is written"),
        "{m}"
    );
    assert!(!m.contains("at the top level"), "{m}");
    assert_eq!(unres[0].loc.as_ref().unwrap().line, 4);
    assert_eq!(copies(&net, "outer>helper"), Some(0));
    let want = expected("hier_unused_nested_unres");
    assert_eq!(
        expanded(&net, "resistor"),
        want["totals"]["resistors"].as_u64().unwrap()
    );
    assert_eq!(
        net.summary().expanded_instances,
        want["totals"]["subckt_instances"].as_u64()
    );

    let net = load(repo("golden/cases/hier_unused_nested_cycle/deck.sp"));
    assert_eq!(net.summary().errors, 0, "{:#?}", all_diags(&net));
    let cycles = with_code(&net, "subckt_cycle");
    assert_eq!(cycles.len(), 1, "{cycles:#?}");
    assert_eq!(cycles[0].level, Level::Warning);
    assert!(
        cycles[0]
            .message
            .contains("`xl` in subckt `outer>loop` calls subckt `outer>loop`"),
        "{}",
        cycles[0].message
    );
    assert_eq!(copies(&net, "outer>loop"), Some(0));
    let want = expected("hier_unused_nested_cycle");
    assert_eq!(
        expanded(&net, "resistor"),
        want["totals"]["resistors"].as_u64().unwrap()
    );
    assert_eq!(net.summary().expanded_note, None);
}
