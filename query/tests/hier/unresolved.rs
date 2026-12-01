//! `X` lines with no definition to bind to (`unresolved_subckt`): an Error
//! where HSPICE rejects the deck, a Warning for a possible Verilog-A module or
//! a subckt inside a `.prot` region.

use crate::common::{all_diags, all_page, expected, load, load_text, repo, with_code};
use crate::{binds, copies, expanded, info};
use netlist_query::Level;

#[test]
fn golden_hier_top_nested_only() {
    // a top-level `X` line calls a name defined only nested in `outer`:
    // HSPICE rejects the deck
    let net = load(repo("golden/cases/hier_top_nested_only/deck.sp"));
    let want = expected("hier_top_nested_only");
    assert!(
        want["extra"]["rejected"]
            .as_str()
            .unwrap()
            .contains("is not found for the element \"x2\"")
    );
    let unres = with_code(&net, "unresolved_subckt");
    assert_eq!(unres.len(), 1, "{unres:#?}");
    assert_eq!(unres[0].level, Level::Error);
    let m = &unres[0].message;
    assert!(m.contains("`x2`") && m.contains("`only`"), "{m}");
    assert!(m.contains("HSPICE rejects"), "{m}");
    assert_eq!(unres[0].loc.as_ref().unwrap().line, 11);
    let s = net.summary();
    assert_eq!(s.errors, 1);
    assert!(
        s.expanded_note
            .as_deref()
            .is_some_and(|n| n.contains("lower bound")),
        "{s:?}"
    );
}

#[test]
fn golden_hier_unres_in_subckt() {
    // `xn` in `t` resolves under x1 (an `outer`), not under x2: HSPICE
    // rejects the deck
    let net = load(repo("golden/cases/hier_unres_in_subckt/deck.sp"));
    let want = expected("hier_unres_in_subckt");
    assert!(
        want["extra"]["rejected"]
            .as_str()
            .unwrap()
            .contains("for the element \"x2.xn\"")
    );
    let unres = with_code(&net, "unresolved_subckt");
    assert_eq!(unres.len(), 1, "{unres:#?}");
    assert_eq!(unres[0].level, Level::Error);
    let m = &unres[0].message;
    assert!(m.contains("`xn` in subckt `t`"), "{m}");
    assert!(m.contains("on 1 of the 2 instance paths of `t`"), "{m}");
    assert_eq!(unres[0].loc.as_ref().unwrap().line, 4);
    assert_eq!(info(&net, "x1.xt.xn.ro").def, "outer>only");
    assert!(net.element_info("x2.xn.ro").is_err());
    let t = net.subckt_info("t", &all_page()).unwrap();
    assert_eq!(t.children[0].unresolved, Some(true));
    assert_eq!(binds(&t.children[0]), ["outer>only"]);
}

#[test]
fn unresolved_callee_one_diagnostic_per_x_line() {
    // `t` calls `only`, which exists only nested in `outer`: it resolves
    // under x1 (an `outer`), not under x2 and x3
    let (_deck, net) = load_text(
        "unresolved",
        "* t\n\
         .subckt t a\n\
         xn a only\n\
         rt a 0 1\n\
         .ends\n\
         .subckt outer a\n\
         .subckt only a\n\
         ro a 0 1\n\
         .ends\n\
         xt a t\n\
         .ends\n\
         x1 1 outer\n\
         x2 2 t\n\
         x3 3 t\n\
         xm 4 missing\n",
    );
    // on instance paths from the root: HSPICE rejects the deck (golden
    // `hier_top_nested_only`, `hier_unres_in_subckt`)
    let warns = with_code(&net, "unresolved_subckt");
    assert_eq!(warns.len(), 2, "{warns:#?}");
    assert!(warns.iter().all(|w| w.level == Level::Error));
    let xn = warns.iter().find(|w| w.message.contains("`xn`")).unwrap();
    assert!(xn.message.contains("`only`"), "{}", xn.message);
    assert!(xn.message.contains("2 of the 3"), "{}", xn.message);
    assert!(xn.message.contains("HSPICE rejects"), "{}", xn.message);
    assert_eq!(xn.loc.as_ref().unwrap().line, 3);
    let xm = warns.iter().find(|w| w.message.contains("`xm`")).unwrap();
    assert!(xm.message.contains("`missing`"), "{}", xm.message);
    assert_eq!(copies(&net, "outer>only"), Some(1));
    assert_eq!(copies(&net, "t"), Some(3));
    // the instances with no definition are not counted, and the summary
    // says so
    assert_eq!(expanded(&net, "resistor"), 4);
    let s = net.summary();
    assert_eq!(s.expanded_instances, Some(5));
    assert!(
        s.expanded_note
            .as_deref()
            .is_some_and(|n| n.contains("unresolved_subckt")),
        "{s:?}"
    );
    let x2 = info(&net, "x2.xn");
    assert_eq!(x2.binds_to, None);
    assert!(!x2.caveats.is_empty());
    assert_eq!(
        info(&net, "x1.xt.xn").binds_to.as_deref(),
        Some("outer>only")
    );
    // a path through an instance with no definition
    assert!(net.element_info("x2.xn.ro").is_err());
}

#[test]
fn verilog_a_callee_is_a_warning() {
    // not probed (hspice.exe runs no Verilog-A, golden/NOTES.md "Choices
    // not probed"): with a `.hdl` line in the first run, or a visible
    // `.model` card of the callee's name whose type is not built in, an
    // `X` line with no subckt definition can call a Verilog-A module: a
    // Warning, not the Error of `hier_top_nested_only`
    for (name, text) in [
        ("hdl", "* t\n.hdl \"res.va\"\nv1 1 0 1\nx1 1 0 myres r=1k\n"),
        (
            "va_model",
            "* t\n.model vres myres\nv1 1 0 1\nx2 1 0 vres\n",
        ),
        (
            "va_model_outer",
            "* t\n.model vres myres\n.subckt w a\nx3 a 0 vres\n.ends\nv1 1 0 1\nxw 1 w\n",
        ),
    ] {
        let (_deck, net) = load_text(name, text);
        let u = with_code(&net, "unresolved_subckt");
        assert_eq!(u.len(), 1, "{name}: {u:#?}");
        assert_eq!(u[0].level, Level::Warning, "{name}");
        assert!(u[0].message.contains("Verilog-A"), "{}", u[0].message);
        // short: a deck loaded without its cell library has one per line
        assert!(u[0].message.len() <= 100, "{}", u[0].message);
        let s = net.summary();
        assert_eq!(s.errors, 0, "{name}: {:#?}", all_diags(&net));
        assert!(
            s.expanded_note
                .as_deref()
                .is_some_and(|n| n.contains("Verilog-A") && n.contains("neither")),
            "{name}: {s:?}"
        );
    }
    // an Error: no `.hdl` and no model card; a `.hdl` line in an `.alter`
    // block only; a model card of a built-in type (`hier_model_callee`);
    // a model card that is not visible from the `X` line (in another
    // subckt)
    for (name, text) in [
        ("no_va", "* t\nv1 1 0 1\nx2 1 0 vres\n.op\n"),
        (
            "hdl_in_alter",
            "* t\nv1 1 0 1\nx2 1 0 vres\n.op\n.alter\n.hdl \"res.va\"\n",
        ),
        (
            "builtin_model",
            "* t\n.model vres nmos level=1\nv1 1 0 1\nx2 1 0 vres\n",
        ),
        (
            "model_elsewhere",
            "* t\n.subckt other a\n.model vres myres\nr1 a 0 1\n.ends\nv1 1 0 1\nx2 1 0 vres\nxo 1 other\n",
        ),
        // a visible model card of a built-in type is never a Verilog-A
        // module, also with a `.hdl` line (`hier_model_callee`)
        (
            "hdl_builtin_model",
            "* t\n.hdl \"res.va\"\n.model rmod r\nv1 1 0 1\nx1 1 0 rmod\n",
        ),
        (
            "hdl_builtin_model_outer",
            "* t\n.hdl \"res.va\"\n.model rmod r\n.subckt w a\nx3 a 0 rmod\n.ends\nv1 1 0 1\nxw 1 w\n",
        ),
        // `s` (S-parameter) is a built-in type
        ("s_model", "* t\n.model smod s\nv1 1 0 1\nx1 1 0 smod\n"),
    ] {
        let (_deck, net) = load_text(name, text);
        let u = with_code(&net, "unresolved_subckt");
        assert_eq!(u.len(), 1, "{name}: {u:#?}");
        assert_eq!(u[0].level, Level::Error, "{name}: {}", u[0].message);
    }
}

#[test]
fn golden_hier_model_callee() {
    // an `X` line that calls the name of an R model card, with no `.hdl`
    // line: HSPICE rejects the deck ("Definition of model/subckt "rmod" is
    // not found for the element "x1"")
    let want = expected("hier_model_callee");
    let rejected = want["extra"]["rejected"].as_str().unwrap();
    assert!(rejected.contains("(deck.sp:4)"), "{rejected}");
    let net = load(repo("golden/cases/hier_model_callee/deck.sp"));
    let u = with_code(&net, "unresolved_subckt");
    let got: Vec<(Level, u32)> = u
        .iter()
        .map(|d| (d.level, d.loc.as_ref().unwrap().line))
        .collect();
    assert_eq!(got, [(Level::Error, 4)], "{u:#?}");
    assert_eq!(net.summary().errors, 1, "{:#?}", all_diags(&net));
}

#[test]
fn x_line_into_a_protected_subckt_is_a_warning() {
    // HSPICE runs the deck (golden `prot_subckt`)
    let net = load(repo("golden/cases/prot_subckt/deck.sp"));
    let unres = with_code(&net, "unresolved_subckt");
    assert_eq!(unres.len(), 1, "{unres:?}");
    assert_eq!(unres[0].level, Level::Warning);
    assert!(
        unres[0].message.contains("`.prot` region"),
        "{}",
        unres[0].message
    );
    let s = net.summary();
    assert_eq!(s.errors, 0);
    let note = s.expanded_note.unwrap_or_default();
    assert!(
        note.contains("prot_subckt") && !note.contains("rejects"),
        "{note}"
    );
    // with no `.prot` region the same line is an Error
    let (_deck, plain) = load_text("unres_plain", "* t\nv1 1 0 1\nx1 1 0 secret\n.end\n");
    assert_eq!(
        with_code(&plain, "unresolved_subckt")[0].level,
        Level::Error
    );
}
