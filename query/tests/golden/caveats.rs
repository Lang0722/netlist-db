//! The caveats of an answer: `.alter` blocks, sweeps, statistical functions,
//! `m` <= 0, and the choices that HSPICE was not run on.

use crate::common::load_text;
use crate::{caveats_hold, golden, param, unresolved, value};
use netlist_query::{Level, Page};

/// A statistical function in a `.param` gives its nominal value with a
/// caveat (golden `stat_nominal`). Directly in an element expression,
/// HSPICE rejects it (golden `stat_direct`): unresolved, naming the
/// function.
#[test]
fn stat_caveat() {
    let net = golden("stat_nominal");
    for (path, f, want) in [
        ("ra", "agauss", 1e3),
        ("rg", "gauss", 2e3),
        ("ru", "aunif", 3e3),
        ("rn", "unif", 4e3),
    ] {
        let ep = net.resolve_element(path).unwrap();
        let r = param(&ep, "r");
        assert_eq!(r.value, Some(want));
        assert!(
            r.caveats
                .iter()
                .any(|c| c.contains(&format!("`{f}`")) && c.contains("nominal")),
            "{path}: {:?}",
            r.caveats
        );
    }
    let net = golden("stat_direct");
    let ep = net.resolve_element("rd").unwrap();
    let why = unresolved(param(&ep, "r"));
    assert!(why.contains("agauss") && why.contains("directly"), "{why}");
}

/// A parameter or element that an `.alter` block changes gets a caveat;
/// the value is the first run's (golden `alter`).
#[test]
fn alter_caveat() {
    let net = golden("alter");
    let ep = net.resolve_element("r1").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(1000.0));
    assert!(caveats_hold(r, ".alter #1"), "{:?}", r.caveats);
    let ep = net.resolve_element("r2").unwrap();
    assert_eq!(param(&ep, "r").value, Some(2000.0));
    assert!(
        ep.caveats.iter().any(|c| c.contains(".alter #2")),
        "{:?}",
        ep.caveats
    );
    let p = net.resolve_param("", "p").unwrap();
    assert_eq!(p.value, Some(1000.0));
    assert!(caveats_hold(&p, ".alter #1"));
}

/// `.alter` blocks: a caveat for an `X` line of the path that a block
/// replaces, for a `.temp` of a block, and for a `.param` function that a
/// block defines again; the values are the first run's.
#[test]
fn alter_more_caveats() {
    let (_d, net) = load_text(
        "alter_more",
        "* t\n.param f(x)='x*2'\nv1 1 0 1\n.subckt s a b w=1\nr1 a b w\nr2 a b 'temper'\nr3 a b 'f(1)'\n.ends\n\
         x1 1 0 s w=5\n.op\n.alter\nx1 1 0 s w=9\n.temp 100\n.param f(x)='x*3'\n.end\n",
    );
    let ep = net.resolve_element("x1.r1").unwrap();
    assert_eq!(param(&ep, "r").value, Some(5.0));
    assert!(
        ep.caveats.iter().any(|c| c.contains(".alter #1")),
        "{:?}",
        ep.caveats
    );
    let p = net.resolve_param("x1", "w").unwrap();
    assert!(p.caveats.iter().any(|c| c.contains(".alter #1")));
    let ep = net.resolve_element("x1.r2").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(25.0));
    assert!(
        caveats_hold(r, "first run has no `.temp`") && caveats_hold(r, "set again by .alter #1"),
        "{:?}",
        r.caveats
    );
    let ep = net.resolve_element("x1.r3").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(2.0));
    assert!(
        caveats_hold(r, "defined again by .alter #1"),
        "{:?}",
        r.caveats
    );
    // `.option tnom`, `.option scale` and a `.model` card of a block
    let (_d, net) = load_text(
        "alter_opts",
        "* t\n.temp 125\n.option scale=1e-6\n.model rm r\n.model nch nmos level=1\nv1 1 0 1\n\
         rr 1 0 rm 1k\nr1 1 0 1k tc1=0.004\nm1 1 1 0 0 nch w=2 l=1\n.op\n\
         .alter\n.option tnom=50 scale=2e-6\n.model rm r tc1=1\n.end\n",
    );
    for (path, name, part) in [
        ("rr", "r", "defines the model again"),
        ("r1", "r", "`.option tnom` is set again by .alter #1"),
        ("m1", "w", "`.option scale` is set again by .alter #1"),
    ] {
        let ep = net.resolve_element(path).unwrap();
        let r = param(&ep, name);
        assert!(caveats_hold(r, part), "{path}: {:?}", r.caveats);
    }
    // `.option parhier` in a block: the first run's value, with a caveat
    let (_d, net) = load_text(
        "alter_parhier",
        "* t\n.param w=4\nv1 1 0 1\n.subckt cc a b w=2\nr1 a b w\n.ends\nx1 1 0 cc w=3\n.op\n\
         .alter\n.option parhier=local\n.end\n",
    );
    let ep = net.resolve_element("x1.r1").unwrap();
    assert_eq!(param(&ep, "r").value, Some(4.0));
    let part = "`.option parhier` is set again by .alter #1";
    assert!(
        ep.caveats.iter().any(|c| c.contains(part)),
        "{:?}",
        ep.caveats
    );
    let p = net.resolve_param("x1", "w").unwrap();
    assert!(
        p.caveats.iter().any(|c| c.contains(part)),
        "{:?}",
        p.caveats
    );
}

/// A name that a first-run analysis sweeps (`.dc`, a `sweep` of `.tran`,
/// `.ac` or `.noise`, a `.data` block that they name) gives a caveat on an
/// answer that uses it: the value is the nominal one, the deck's, which is
/// the `.op` value (golden `sweep_op`). The caveat is not probed. HSPICE P-2019.06 ignores `.step` with a warning (golden
/// `step_param`, `step_plain`, `step_lin`), so it sweeps nothing.
#[test]
fn sweep_caveat() {
    let (_d, net) = load_text(
        "sweep",
        "* t\n.param rval=2k rb=1k rc=3k rd=4k\nv1 1 0 1\nv2 2 0 2\n\
         r1 1 0 'rval*2'\nr2 1 0 rb\nr3 1 0 rc\nr4 1 0 rd\nr5 1 0 1k tc1=0.001\n\
         .subckt s a b rval=7\nrs a b rval\n.ends\nx1 1 0 s\n\
         .dc rval 1k 3k 1k v2 0 1 0.5\n\
         .data d1 rb\n+ 1k\n+ 2k\n.enddata\n\
         .tran 1n 10n sweep data=d1\n.ac dec 10 1 1g sweep temp -40 125 5\n.op\n\
         .step param re 1 2 1\nr6 1 0 re\n.param re=5\n\
         .alter\n.dc rd 1 2 1\n.end\n",
    );
    let ep = net.resolve_element("r6").unwrap();
    let r = param(&ep, "r");
    assert!(!caveats_hold(r, "swept"), "{:?}", r.caveats);
    for case in ["step_param", "step_plain", "step_lin"] {
        let net = golden(case);
        let ep = net.resolve_element("r1").unwrap();
        let r = param(&ep, "r");
        assert_eq!(r.value, Some(2000.0));
        assert!(!caveats_hold(r, "swept"), "{case}: {:?}", r.caveats);
        let s = net.summary();
        assert_eq!(s.errors, 0, "{case}");
        let d = net.diagnostics(None, &Page::default()).unwrap();
        assert!(
            d.items.iter().any(|x| x.code == "unknown_command"
                && x.level == Level::Warning
                && x.message.contains("ignores it with a warning")),
            "{case}: {:?}",
            d.items
        );
    }
    // the second variable of `.dc` after a typed first sweep (`lin`,
    // `dec`, `oct`, `poi`), after `start=`/`stop=`/`step=`, and after
    // values that are names
    let (_d, two) = load_text(
        "sweep_two",
        "* t\n.param p1=1 p2=2 p3=3 p4=4 p5=5 p6=6 p7=7 vmax=1\nv1 1 0 1\n\
         r1 1 0 p1\nr2 1 0 p2\nr3 1 0 p3\nr4 1 0 p4\nr5 1 0 p5\nr6 1 0 p6\nr7 1 0 p7\n\
         .dc v1 lin 11 0 1 p1 lin 3 1k 3k\n.dc v1 dec 10 1 100 p2 0 1 0.5\n\
         .dc v1 oct 2 1 4 p3 oct 2 1 4\n.dc v1 poi 3 0 0.5 1 p4 poi 2 1 2\n\
         .dc v1 start=0 stop=1 step=0.1 p5 0 1 0.5\n.dc v1 0 vmax 0.1 p6 0 1 0.5\n\
         .end\n",
    );
    for path in ["r1", "r2", "r3", "r4", "r5", "r6"] {
        let ep = two.resolve_element(path).unwrap();
        let r = param(&ep, "r");
        let p = format!("`p{}` is swept by .dc", &path[1..]);
        assert!(caveats_hold(r, &p), "{path}: {:?}", r.caveats);
    }
    let ep = two.resolve_element("r7").unwrap();
    assert!(!caveats_hold(param(&ep, "r"), "swept"));
    // the values of a sweep are not swept names
    let ep = two.resolve_element("v1").unwrap();
    assert!(caveats_hold(param(&ep, "dc"), "`v1` is swept by .dc"));
    let r = two.resolve_param("", "vmax").unwrap();
    assert!(!caveats_hold(&r, "swept"), "{:?}", r.caveats);
    let ep = net.resolve_element("r1").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(4000.0));
    assert!(
        caveats_hold(r, "`rval` is swept by .dc at") && caveats_hold(r, "nominal value"),
        "{:?}",
        r.caveats
    );
    let ep = net.resolve_element("r2").unwrap();
    let r = param(&ep, "r");
    assert!(
        caveats_hold(r, "swept by .tran") && caveats_hold(r, "`.data` block `d1`"),
        "{:?}",
        r.caveats
    );
    // not swept: `rc`; `rd` only in an `.alter` block
    for path in ["r3", "r4"] {
        let ep = net.resolve_element(path).unwrap();
        let r = param(&ep, "r");
        assert!(!caveats_hold(r, "swept"), "{path}: {:?}", r.caveats);
    }
    // under GLOBAL the swept top-level `rval` beats the subckt default;
    // under LOCAL the default wins, and it is not swept
    let ep = net.resolve_element("x1.rs").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(2000.0));
    assert!(caveats_hold(r, "`rval` is swept"), "{:?}", r.caveats);
    let (_d, local) = load_text(
        "sweep_local",
        "* t\n.option parhier=local\n.param rval=2k\nv1 1 0 1\n\
         .subckt s a b rval=7\nrs a b rval\n.ends\nx1 1 0 s\n.dc rval 1k 3k 1k\n.end\n",
    );
    let ep = local.resolve_element("x1.rs").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(7.0));
    assert!(!caveats_hold(r, "swept"), "{:?}", r.caveats);
    // a swept source and a swept temperature
    let ep = net.resolve_element("v2").unwrap();
    assert!(caveats_hold(param(&ep, "dc"), "`v2` is swept by .dc"));
    let ep = net.resolve_element("v1").unwrap();
    assert!(!caveats_hold(param(&ep, "dc"), "swept"));
    let ep = net.resolve_element("r5").unwrap();
    assert!(
        caveats_hold(param(&ep, "r"), "`temp` is swept by .ac"),
        "{:?}",
        param(&ep, "r").caveats
    );
    let r = net.resolve_param("", "rval").unwrap();
    assert!(caveats_hold(&r, "swept by .dc"), "{:?}", r.caveats);
    // under GLOBAL a swept top-level `.param` beats an `X`-line override:
    // the override's caveat gives the value that the instance uses, and
    // the sweep of that value
    let (_d, ovr) = load_text(
        "sweep_ovr",
        "* t\n.param p=1k\nv1 1 0 1\n.subckt cell a b p=1\nrc a b p\n.ends\n\
         x2 1 0 cell p=9\n.dc p 1k 2k 100\n.end\n",
    );
    let ep = ovr.resolve_element("x2").unwrap();
    let p = param(&ep, "p");
    assert_eq!(p.value, Some(9.0));
    assert!(
        caveats_hold(p, "the instance uses p = 1000") && caveats_hold(p, "`p` is swept by .dc"),
        "{:?}",
        p.caveats
    );
}

/// A caveat that users read names no internal document.
#[test]
fn sweep_caveat_has_no_internal_citation() {
    let (_d, net) = load_text(
        "sweep_citation",
        "* t\n.param pv=1k\nv1 1 0 1\nr1 1 0 pv\n.dc pv 1k 2k 1k\n.end\n",
    );
    let ep = net.resolve_element("r1").unwrap();
    let r = param(&ep, "r");
    assert!(caveats_hold(r, "`pv` is swept by .dc"), "{:?}", r.caveats);
    assert!(!caveats_hold(r, "spec"), "{:?}", r.caveats);
}

/// An answer gives all its caveats, each once.
#[test]
fn every_caveat_is_given() {
    let n = 60;
    let mut text = String::from("* t\nv1 1 0 1\n");
    for i in 1..=n {
        text.push_str(&format!(".param p{i}={i}\n.dc p{i} 0 1 0.5\n"));
    }
    let sum: Vec<String> = (1..=n).map(|i| format!("p{i}")).collect();
    text.push_str(&format!("r1 1 0 '{}'\n.end\n", sum.join("+")));
    let (_d, net) = load_text("caveats_many", &text);
    let ep = net.resolve_element("r1").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some((n * (n + 1) / 2) as f64));
    assert_eq!(r.caveats.len(), n, "{:?}", r.caveats);
    for i in 1..=n {
        let swept = format!("`p{i}` is swept");
        let said = r.caveats.iter().filter(|c| c.starts_with(&swept)).count();
        assert_eq!(said, 1, "p{i}");
    }
    // one name: one caveat
    assert_eq!(net.resolve_param("", "p1").unwrap().caveats.len(), 1);
}

/// `m` <= 0 through an expression: HSPICE rejects the deck (golden
/// `elem_m_zero`), so the value has a caveat.
#[test]
fn m_expression_not_positive() {
    let (_d, net) = load_text(
        "mexpr",
        "* t\n.param mz=0\nv1 1 0 1\nr1 1 0 1k m=mz\n.end\n",
    );
    let ep = net.resolve_element("r1").unwrap();
    let m = param(&ep, "m");
    assert_eq!(m.value, Some(0.0));
    assert!(caveats_hold(m, "HSPICE rejects"), "{:?}", m.caveats);
}

/// `m` <= 0 from an expression on an `X` line of the path: HSPICE rejects
/// the deck (golden `m_expr_zero`), so the answers below it have a caveat.
#[test]
fn m_expression_on_path() {
    let net = golden("m_expr_zero");
    let ep = net.resolve_element("x1.xq.r2").unwrap();
    assert_eq!(param(&ep, "r").value, Some(1000.0));
    assert!(
        ep.caveats.iter().any(|c| c.contains("m_expr_zero")),
        "{:?}",
        ep.caveats
    );
    let (_d, net) = load_text(
        "m_path",
        "* t\n.param k=3\nv1 1 0 1\n.subckt s a b k=1\nr1 a b 1k\n.ends\n\
         x1 1 0 s m='1-2'\nx2 1 0 s m='k-1'\n.end\n",
    );
    let ep = net.resolve_element("x1.r1").unwrap();
    assert!(
        ep.caveats.iter().any(|c| c.contains("HSPICE rejects")),
        "{:?}",
        ep.caveats
    );
    let p = net.resolve_param("x1", "k").unwrap();
    assert!(p.caveats.iter().any(|c| c.contains("HSPICE rejects")));
    // `m='k-1'` in the line's scope: 3 - 1 (not the instance's 1 - 1)
    let ep = net.resolve_element("x2.r1").unwrap();
    assert!(ep.caveats.is_empty(), "{:?}", ep.caveats);
}

/// The parameter forms that HSPICE was not run on (golden/NOTES.md,
/// "Choices not probed"): a function that calls itself, a statistical
/// function in an `X` line override, a `.model` card in a subckt, a third
/// number after a name value, several temperatures.
#[test]
fn unprobed_choices() {
    let (_d, net) = load_text(
        "unprobed",
        "* t\n.temp 30\n.temp 60\n.param f(x)='x<1 ? 1 : x*f(x-1)' rval=2k\nv1 1 0 1\n\
         .subckt s a b w=1\n.model rm r\nr1 a b rm\nr2 a b 'w*2'\n.ends\n\
         x1 1 0 s w='agauss(1,0.1,3)'\nx2 1 0 s w=3\nrf 1 0 'f(3)'\nr9 1 0 rm 0.004\n\
         r8 1 0 rval 0.004 1e-5 3\nrt 1 0 'temper'\n.end\n",
    );
    // a function that calls itself with other arguments has the value of
    // its calls when they end (the engine: only calls nested more than
    // kMaxCallDepth deep have no value)
    assert_eq!(value(&net, "rf", "r"), 6.0);
    // a statistical function in an `X`-line override is not an element
    // value: its nominal value, with a caveat (the engine's rule)
    let ep = net.resolve_element("x1.r2").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(2.0));
    assert!(
        caveats_hold(r, "`agauss` gives its nominal"),
        "{:?}",
        r.caveats
    );
    assert_eq!(value(&net, "x2.r2", "r"), 6.0);
    // the card in the subckt is visible from its lines only
    let ep = net.resolve_element("x2.r1").unwrap();
    assert_eq!(ep.model.as_deref(), Some("rm"));
    let ep = net.resolve_element("r9").unwrap();
    assert_eq!(ep.model, None);
    assert!(unresolved(param(&ep, "r")).contains("rm"));
    let ep = net.resolve_element("r8").unwrap();
    assert_eq!(param(&ep, "r").value, Some(2000.0));
    assert_eq!(param(&ep, "tc1").value, Some(0.004));
    assert_eq!(param(&ep, "tc2").value, Some(1e-5));
    assert!(
        caveats_hold(param(&ep, "r"), "no place"),
        "{:?}",
        param(&ep, "r").caveats
    );
    let ep = net.resolve_element("rt").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(30.0));
    assert!(
        caveats_hold(r, "more than one temperature"),
        "{:?}",
        r.caveats
    );
}

/// A chain lists every step, also when there are hundreds: a sum of 600
/// parameters (as 30 sums of 20: an expression has a limit of depth).
#[test]
fn a_long_chain_is_whole() {
    let mut text = String::from("* t\n");
    for p in 0..600 {
        text.push_str(&format!(".param p{p}=1\n"));
    }
    for q in 0..30 {
        let terms: Vec<String> = (0..20).map(|j| format!("p{}", 20 * q + j)).collect();
        text.push_str(&format!(".param q{q}='{}'\n", terms.join("+")));
    }
    let terms: Vec<String> = (0..30).map(|q| format!("q{q}")).collect();
    text.push_str(&format!(".param sum='{}'\nrs 1 0 sum\n", terms.join("+")));
    let (_d, net) = load_text("long_chain", &text);
    let ep = net.resolve_element("rs").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(600.0));
    // the line, `sum`, 30 `q`, 600 `p`: each once
    assert_eq!(r.chain.len(), 632);
}

/// Small rules of the answers: a value out of range after the element
/// `scale=` or in a PWL has no number; a long expression that does not
/// parse is quoted in part; the function of a source with a DC value says
/// that `.op` uses the DC value; an `.alter` `.param` at the top level
/// gives no caveat on a definition below the top level that wins under
/// LOCAL; an undefined name says that HSPICE rejects the deck (golden
/// `pe_scope_global`).
#[test]
fn answer_details() {
    let long = vec!["q"; 400].join("+(");
    let (_d, net) = load_text(
        "details",
        &format!(
            "* t\nv1 1 0 1\nr1 1 0 1e300 scale=1e10\nv2 2 0 PWL(0 -1e308 1n 1e308) TD=-0.5n\n\
             r3 1 0 '{long}'\nv4 4 0 DC 1 SIN(0 1 1meg)\n.end\n"
        ),
    );
    let ep = net.resolve_element("r1").unwrap();
    assert!(unresolved(param(&ep, "r")).contains("out of the range"));
    let ep = net.resolve_element("v2").unwrap();
    assert!(unresolved(param(&ep, "dc")).contains("out of the range"));
    let ep = net.resolve_element("r3").unwrap();
    let why = unresolved(param(&ep, "r"));
    assert!(why.len() < 400 && why.contains('…'), "{why}");
    let ep = net.resolve_element("v4").unwrap();
    assert_eq!(param(&ep, "dc").value, Some(1.0));
    assert!(unresolved(param(&ep, "sin")).contains("DC value of the line"));
    for (mode, alter) in [("local", false), ("global", true)] {
        let (_d, net) = load_text(
            &format!("alter_{mode}"),
            &format!(
                "* t\n.option parhier={mode}\nv1 1 0 1\n\
                 .subckt c a b\n.param a=2\nr1 a b a\n.ends\nx1 1 0 c\n.op\n\
                 .alter\n.param a=3\n.end\n"
            ),
        );
        let ep = net.resolve_element("x1.r1").unwrap();
        let r = param(&ep, "r");
        assert_eq!(r.value, Some(2.0));
        assert_eq!(
            caveats_hold(r, ".alter #1"),
            alter,
            "{mode}: {:?}",
            r.caveats
        );
    }
    let ep = golden("pe_scope_global").resolve_element("x1.r1").unwrap();
    let why = unresolved(param(&ep, "r"));
    assert!(why.contains("`b`") && why.contains("rejects"), "{why}");
    // a function that only the calling subckt defines, called in the body
    // of a top-level function (golden `func_body_undef_global`)
    let ep = golden("func_body_undef_global")
        .resolve_element("x1.r1")
        .unwrap();
    let why = unresolved(param(&ep, "r"));
    assert!(why.contains("`hq`") && why.contains("rejects"), "{why}");
    // the name `h` (golden `func_nested_global`): HSPICE reads `h(...)` as
    // an output variable, so the reason hedges
    let ep = golden("func_nested_global")
        .resolve_element("x1.r1")
        .unwrap();
    let why = unresolved(param(&ep, "r"));
    assert!(
        why.contains("`h`")
            && why.contains("rejects this deck or reads the name as an output variable"),
        "{why}"
    );
    // an overflow names the numbers in short form
    let (_d, net) = load_text(
        "overflow",
        "* t\n.param big=1e308\nv1 1 0 1\nr1 1 0 'big*big'\n.end\n",
    );
    let ep = net.resolve_element("r1").unwrap();
    let why = unresolved(param(&ep, "r"));
    assert!(why.len() < 100 && why.contains("1e308"), "{why}");
}
