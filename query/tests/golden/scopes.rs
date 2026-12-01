//! Where a name is looked up: `.option parhier`, the scopes of an instance
//! path, `X`-line overrides, `resolve_param` scopes and `top=`.

use crate::common::load_text;
use crate::{approx, caveats_hold, golden, param, unresolved, value};
use netlist_query::{LoadOptions, Netlist, Page, QueryError, StepKind};

/// The chain lists the definitions that gave the value; the winner of
/// the name the element uses comes last (golden `parhier_*`).
#[test]
fn chain_shows_winner() {
    for (case, kind, want) in [
        ("parhier_global", StepKind::GlobalParam, 4.0),
        ("parhier_default", StepKind::GlobalParam, 4.0),
        ("parhier_local", StepKind::InstanceOverride, 3.0),
    ] {
        let net = golden(case);
        let ep = net.resolve_element("x1.r1").unwrap();
        let r = param(&ep, "r");
        assert_eq!(r.value, Some(want), "{case}");
        assert_eq!(r.chain[0].kind, StepKind::ElementParam, "{case}");
        let last = r.chain.last().unwrap();
        assert_eq!((last.kind, last.value), (kind, Some(want)), "{case}");
        assert!(last.text.contains(&format!("{want}")), "{case}: {last:?}");
        assert!(last.loc.is_some());
        // resolve_param in the instance scope gives the same winner
        let p = net.resolve_param("x1", "WhoWins").unwrap();
        assert_eq!(p.value, Some(want), "{case}");
        assert_eq!(p.chain.last().unwrap().kind, kind);
    }
    // a scope chain: x10.xi.r10 of nested_global is u = w*5 with the
    // top-level w = 9 (golden: 45)
    let net = golden("nested_global");
    let ep = net.resolve_element("x10.xi.r10").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(45.0));
    let kinds: Vec<StepKind> = r.chain.iter().map(|s| s.kind).collect();
    assert_eq!(
        kinds,
        [
            StepKind::ElementParam,
            StepKind::InstanceOverride,
            StepKind::GlobalParam
        ],
        "{:?}",
        r.chain
    );
    assert_eq!(r.chain[1].scope, "x10.xi");
    assert_eq!(r.chain[2].scope, "");
}

/// `resolve_param`: a scope path names an instance (or `""`, the top
/// level, also in a bare netlist); an unknown name gives close names.
#[test]
fn resolve_param_scopes() {
    let net = golden("inherit");
    let ep = net.resolve_element("x1.xc.r2").unwrap();
    let want = param(&ep, "r").value.unwrap();
    assert_eq!(want, 4.0);
    // a device path is not a scope
    assert!(matches!(
        net.resolve_param("x1.xc.r2", "k"),
        Err(QueryError::BadArgument(_))
    ));
    let p = net.resolve_param("x1.xc", "k").unwrap();
    assert_eq!(p.value, Some(want));
    assert_eq!(net.resolve_param("X1", "kk").unwrap().value, Some(3.0));
    match net.resolve_param("x1.xc", "kkk") {
        Err(QueryError::NotFound { suggestions, .. }) => {
            assert!(suggestions.iter().any(|s| s == "kk"), "{suggestions:?}")
        }
        other => panic!("{other:?}"),
    }
    // a bare netlist: the top-level `.param` lines still resolve
    let (_d, net) = load_text(
        "bare",
        ".subckt cell a b w=1\nr1 a b w\n.ends\n.param top=5\n",
    );
    assert_eq!(net.resolve_param("", "top").unwrap().value, Some(5.0));
    assert!(net.resolve_element("x1.r1").is_err());
    // `top=` makes the subckt the root: its defaults are its values
    let net = Netlist::load(&LoadOptions {
        top: Some("cell".to_owned()),
        ..LoadOptions::new(_d.main.clone())
    })
    .unwrap();
    let ep = net.resolve_element("r1").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(1.0));
    assert_eq!(r.chain.last().unwrap().kind, StepKind::SubcktDefault);
}

/// The text of an `X`-line override is evaluated in the scope of the
/// instance that the line makes (golden `ovr_scope_local`,
/// `ovr_scope_child_global`, `ovr_scope_more_local`); the overridden name
/// itself comes from the scope above (golden `ovr_self_local`), and with
/// none there HSPICE rejects the deck (golden `ovr_self_global`); `m` is
/// evaluated in the line's scope (golden `ovr_scope_more_local`).
#[test]
fn override_scope() {
    let net = golden("ovr_scope_local");
    let p = net.resolve_param("x1", "l").unwrap();
    assert_eq!(p.value, Some(6.0));
    let steps: Vec<(StepKind, &str)> = p.chain.iter().map(|s| (s.kind, s.scope.as_str())).collect();
    assert_eq!(
        steps,
        [
            (StepKind::InstanceOverride, "x1"),
            (StepKind::SubcktDefault, "x1")
        ],
        "{:?}",
        p.chain
    );
    // the `X` line itself: its overrides in the new instance's scope
    let ep = net.resolve_element("x2").unwrap();
    assert_eq!(param(&ep, "l").value, Some(15.0));
    assert_eq!(param(&ep, "w").value, Some(5.0));
    let net = golden("ovr_scope_child_global");
    assert_eq!(net.resolve_param("x1", "l").unwrap().value, Some(6.0));
    let net = golden("ovr_self_local");
    let p = net.resolve_param("x1", "w").unwrap();
    assert_eq!(p.value, Some(12.0));
    assert_eq!(p.chain.last().unwrap().kind, StepKind::GlobalParam);
    assert_eq!(value(&net, "x1", "w"), 12.0);
    let net = golden("ovr_self_global");
    for r in [
        param(&net.resolve_element("x1.r1").unwrap(), "r").clone(),
        param(&net.resolve_element("x1").unwrap(), "w").clone(),
    ] {
        let why = unresolved(&r);
        assert!(why.contains("ovr_self_global"), "{why}");
    }
    let net = golden("ovr_scope_more_local");
    assert_eq!(value(&net, "x2", "m"), 2.0, "m in the line's scope");
    assert_eq!(value(&net, "x1", "l"), 6.0);
    // an `X` line with no visible definition: the scope of an override
    // expression is not known; a number has its value
    let (_d, net) = load_text(
        "ovr_unbound",
        "* t\n.param k=2\nv1 1 0 1\nx1 1 0 nosuch w=3 l='k*2'\n.end\n",
    );
    let ep = net.resolve_element("x1").unwrap();
    assert_eq!(param(&ep, "w").value, Some(3.0));
    assert!(unresolved(param(&ep, "l")).contains("no visible definition"));
}

/// Under GLOBAL a definition above a new instance beats the override on
/// its `X` line (golden `nested_global`, `parhier_global`):
/// `resolve_element` on the `X` line gives the override's own value, with a
/// caveat that names the winning definition and the value the instance
/// uses (which `resolve_param` gives). Under LOCAL the override wins.
#[test]
fn shadowed_override_caveat() {
    let net = golden("nested_global");
    for (path, name, own, used, winner) in [
        ("x7.xi", "q", 5.0, 2.0, "the `.subckt` default of `x7`"),
        ("x6.xi", "p", 5.0, 3.0, "the `X`-line override of `x6`"),
        ("x8.xi", "s", 7.0, 6.0, "the body `.param` of `x8`"),
    ] {
        let ep = net.resolve_element(path).unwrap();
        let p = param(&ep, name);
        assert_eq!(p.value, Some(own), "{path}");
        let shown = format!("the instance uses {name} = {used} (");
        assert!(
            caveats_hold(p, &shown) && caveats_hold(p, winner),
            "{path}: {:?}",
            p.caveats
        );
        let scope = path.to_owned();
        assert_eq!(net.resolve_param(&scope, name).unwrap().value, Some(used));
    }
    // x9.xm.xi: `t=8` loses to x9's `t=4`; x10.xi: `u` is defined nowhere
    // above, so the override wins and has no caveat
    let ep = net.resolve_element("x9.xm.xi").unwrap();
    assert!(caveats_hold(param(&ep, "t"), "t = 4"));
    let ep = net.resolve_element("x10.xi").unwrap();
    assert!(param(&ep, "u").caveats.is_empty(), "{:?}", ep.params);
    let ep = golden("parhier_global").resolve_element("x1").unwrap();
    let p = param(&ep, "whowins");
    assert_eq!(p.value, Some(3.0));
    assert!(
        caveats_hold(p, "the top-level `.param`") && caveats_hold(p, "whowins = 4"),
        "{:?}",
        p.caveats
    );
    // LOCAL: the override wins, no caveat
    let ep = golden("parhier_local").resolve_element("x1").unwrap();
    assert!(param(&ep, "whowins").caveats.is_empty());
    // a winner of 0 is written `0`
    let (_d, net) = load_text(
        "shadow_zero",
        "* t\n.param z=0\n.subckt c a b z=1\nr1 a b 'z+1'\n.ends\nx1 1 0 c z=5\nv1 1 0 1\n.end\n",
    );
    let ep = net.resolve_element("x1").unwrap();
    assert!(caveats_hold(param(&ep, "z"), "z = 0 "), "{:?}", ep.params);
    // the override text and the winning value share the caveats of the
    // `.alter` and of the sweep of `p`: each is listed once
    let (_d, net) = load_text(
        "shadow_dup",
        "* t\n.param p=1k\n.subckt cell a b p=5\nrc a b p\n.ends\nv1 1 0 1\n\
         x2 1 0 cell p='p*2'\n.dc p 1k 2k 100\n.alter\n.param p=3k\n.end\n",
    );
    let ep = net.resolve_element("x2").unwrap();
    let p = param(&ep, "p");
    assert!(caveats_hold(p, "p = 1000 ("), "{:?}", p.caveats);
    for part in ["changed by .alter #1", "swept by .dc"] {
        assert_eq!(
            p.caveats.iter().filter(|c| c.contains(part)).count(),
            1,
            "{part}: {:?}",
            p.caveats
        );
    }
}

/// `top` set to a nested definition: the definitions it is written inside
/// are scopes too (golden/NOTES.md, "Choices not probed").
#[test]
fn top_nested_scopes() {
    let (d, _) = load_text(
        "top_nested",
        "* t\n.subckt outer a b k=5\n.param q=7\n.subckt deep c d\nr1 c d 'k+q'\n.ends\nxd a b deep\n.ends\nx1 1 0 outer\n.end\n",
    );
    let net = Netlist::load(&LoadOptions {
        top: Some("outer>deep".to_owned()),
        ..LoadOptions::new(d.main.clone())
    })
    .unwrap();
    assert_eq!(value(&net, "r1", "r"), 12.0);
    let k = net.resolve_param("", "k").unwrap();
    assert_eq!(k.value, Some(5.0));
    // the scopes of `top=` and the definitions it is written inside have
    // no instance path
    assert_eq!(k.chain[0].scope, "(outer)");
}

/// Under `parhier=local`, a body `.param` or a default that reads its own
/// name reads it at the level above, and a value passed whose text leads
/// back to it is computed, as a whole, at the level above (decks
/// `q_cycle_*`). A loop at the top level stays an error.
#[test]
fn local_self_read_is_no_cycle() {
    let head = "* t\n.option parhier=local\n.model n nmos level=54\n";
    let cases: [(&str, &str, &str, f64); 6] = [
        (
            "passed_loop",
            ".param k=2 c=1u\n.subckt s d g a=1u\n.param c='a*3'\nM1 d g 0 0 n l=c w=a\n.ends\nX1 d g s a='c*k'\n",
            "x1.m1",
            2e-6,
        ),
        (
            "body_self",
            ".param w=2u\n.subckt c d g s b\n.param w='w*3'\nM1 d g s b n l=1u w=w\n.ends\nx1 d g s b c\n",
            "x1.m1",
            6e-6,
        ),
        (
            "default_self",
            ".param w=2u\n.subckt c d g s b w='w*3'\nM1 d g s b n l=1u w=w\n.ends\nx1 d g s b c\n",
            "x1.m1",
            6e-6,
        ),
        (
            "self_two_levels",
            ".subckt leaf d g s b\n.param w='w*3'\nM1 d g s b n l=1u w=w\n.ends\n.subckt mid d g s b\n.param w=1u\nx1 d g s b leaf\n.ends\nx1 d g s b mid\n",
            "x1.x1.m1",
            3e-6,
        ),
        (
            "passed_loop_other",
            ".param a=1u k=2\n.subckt c d g s b\n.param q='a*3'\nM1 d g s b n l=1u w=a\n.ends\nx1 d g s b c a='q*k'\n.param q=5u\n",
            "x1.m1",
            10e-6,
        ),
        (
            "passed_loop_top",
            ".param k=2 c=7u\n.subckt cc d g s b\n.param c='a*3'\nM1 d g s b n l=1u w=a\n.ends\nx1 d g s b cc a='c*k'\n",
            "x1.m1",
            14e-6,
        ),
    ];
    for (name, body, path, w) in cases {
        let (_d, net) = load_text(name, &format!("{head}{body}V1 d 0 1\n.end\n"));
        approx(value(&net, path, "w"), w);
    }
    let (_d, net) = load_text(
        "passed_loop_l",
        &format!(
            "{head}.param k=2 c=1u\n.subckt s d g a=1u\n.param c='a*3'\nM1 d g 0 0 n l=c w=a\n.ends\nX1 d g s a='c*k'\nV1 d 0 1\n.end\n"
        ),
    );
    approx(value(&net, "x1.m1", "l"), 6e-6);
    // a true loop at the top level keeps its error
    let (_d, net) = load_text(
        "top_loop",
        &format!("{head}.param a=b b=a\nR1 1 0 'a'\n.end\n"),
    );
    let ep = net.resolve_element("r1").unwrap();
    assert!(unresolved(param(&ep, "r")).starts_with("cycle:"));
}

/// Only a top-level `.option parhier` sets the mode, and a bare
/// `.option parhier` means local (decks `oph_sub`, `oph_flag`).
#[test]
fn parhier_option_forms() {
    let (_d, net) = load_text(
        "parhier_in_subckt",
        "* t\n.param k=1u\n.model n nmos level=54\n.subckt z d g\n.option parhier=local\n.ends\n\
         .subckt s d g k=2u\nM1 d g 0 0 n l=k w=1u\n.ends\nX1 d g s\nV1 d 0 1\n.end\n",
    );
    assert_eq!(net.summary().parhier, "global");
    approx(value(&net, "x1.m1", "l"), 1e-6);
    let (_d, net) = load_text(
        "parhier_bare",
        "* t\n.option parhier\n.param k=1u\n.model n nmos level=54\n\
         .subckt s d g k=2u\nM1 d g 0 0 n l=k w=1u\n.ends\nX1 d g s\nV1 d 0 1\n.end\n",
    );
    assert_eq!(net.summary().parhier, "local");
    approx(value(&net, "x1.m1", "l"), 2e-6);
    let d = net.diagnostics(None, &Page::default()).unwrap();
    assert!(
        d.items.iter().all(|x| x.code != "bad_option_value"),
        "{:?}",
        d.items
    );
}
