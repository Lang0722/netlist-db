//! `.param` functions: their scope, the creation order of instances under
//! LOCAL, calls in function bodies, and built-in function names.

use crate::common::load_text;
use crate::{approx, caveats_hold, golden, param, unresolved, value};
use netlist_query::StepKind;

/// `.param f(a,b)` functions: GLOBAL looks at the top level first, then
/// down the instance path (golden `func_scope`, `func_two_levels_global`);
/// LOCAL looks at the scope of the call, then up the path, nearest first,
/// then at the top level (golden `func_scope_local`, `ovr_self_combo`,
/// `func_levels_local`; `function_creation_order` pins the exception). A
/// function defined only in a subckt is visible there and below. A free name in the body is
/// resolved where the function is defined, also for a function defined in
/// a subckt (golden `func_free_local`, `func_nested_local`).
#[test]
fn param_function_scope() {
    // the argument list can go on on a `+` line (golden `func_args_plus`)
    let net = golden("func_args_plus");
    assert_eq!(net.summary().errors, 0);
    assert_eq!(value(&net, "r1", "r"), 3000.0);
    for (case, own) in [("func_scope", 2000.0), ("func_scope_local", 3000.0)] {
        let net = golden(case);
        assert_eq!(value(&net, "x1.r1", "r"), own, "{case}");
        assert_eq!(value(&net, "x1.xl.rl", "r"), 2000.0, "{case}");
        assert_eq!(value(&net, "x2.xl.rg", "r"), 5000.0, "{case}");
        let ep = net.resolve_element("x2.xl.rg").unwrap();
        let g: Vec<&str> = param(&ep, "r")
            .chain
            .iter()
            .filter(|s| s.kind == StepKind::ParamFunction)
            .map(|s| s.scope.as_str())
            .collect();
        assert_eq!(g, ["x2"], "{case}: g is defined in x2's subckt");
    }
    let ep = golden("func_free_local").resolve_element("x1.r1").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(2000.0));
    assert!(r.caveats.is_empty(), "{:?}", r.caveats);
    let (_d, net) = load_text(
        "funcs",
        "* t\n.param f(x)='x*2' k=10 h(x)='x*k'\nv1 1 0 1\n\
         .subckt a n1 n2\n.param g(x)='x+100' k=1\nra n1 n2 'f(3)+g(1)'\nrh n1 n2 'h(2)'\nxb n1 n2 b\n.ends\n\
         .subckt b n1 n2\nrb n1 n2 'g(2)'\n.ends\n\
         .subckt c n1 n2\n.param f(x)='x*3'\nrc n1 n2 'f(2)'\nrg n1 n2 'g(2)'\n.ends\n\
         x1 1 0 a\nx2 1 0 c\nr0 1 0 'f(5)'\nr9 1 0 'g(1)'\n.end\n",
    );
    let ep = net.resolve_element("x1.ra").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(107.0));
    let funcs: Vec<(&str, &str)> = r
        .chain
        .iter()
        .filter(|s| s.kind == StepKind::ParamFunction)
        .map(|s| (s.name.as_str(), s.scope.as_str()))
        .collect();
    assert_eq!(funcs, [("f", ""), ("g", "x1")]);
    assert_eq!(value(&net, "x1.xb.rb", "r"), 102.0);
    assert_eq!(value(&net, "x2.rc", "r"), 4.0, "GLOBAL: the top-level f");
    assert_eq!(value(&net, "r0", "r"), 10.0);
    for path in ["x2.rg", "r9"] {
        let ep = net.resolve_element(path).unwrap();
        let why = unresolved(param(&ep, "r"));
        assert!(why.contains('g'), "{path}: {why}");
    }
    // `k` in the body of the top-level `h` is the top-level k = 10, not
    // the k = 1 of the calling subckt (golden `func_free_local`)
    let ep = net.resolve_element("x1.rh").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(20.0));
    assert!(r.caveats.is_empty(), "{:?}", r.caveats);
    // under LOCAL, `k` in the body of `a`'s `q` is `a`'s k = 1, also when
    // `q` is called from `b` below it, whose default is k = 7 (golden
    // `func_nested_local`: x3.xk.r3)
    let (_d, net) = load_text(
        "funcs_local",
        "* t\n.option parhier=local\n.param k=10\nv1 1 0 1\n\
         .subckt a n1 n2\n.param k=1 q(x)='x*k'\nrq n1 n2 'q(2)'\nxb n1 n2 b\n.ends\n\
         .subckt b n1 n2 k=7\nrq n1 n2 'q(2)'\n.ends\nx1 1 0 a\n.end\n",
    );
    for path in ["x1.rq", "x1.xb.rq"] {
        let ep = net.resolve_element(path).unwrap();
        let r = param(&ep, "r");
        assert_eq!(r.value, Some(2.0), "{path}");
        assert!(r.caveats.is_empty(), "{path}: {:?}", r.caveats);
    }
    let net = golden("func_nested_local");
    for (path, want) in [
        ("x1.r1", 2000.0),
        ("x2.xk.r2", 5000.0),
        ("x3.xk.r3", 2000.0),
    ] {
        let ep = net.resolve_element(path).unwrap();
        let r = param(&ep, "r");
        assert_eq!(r.value, Some(want), "{path}");
        assert!(r.caveats.is_empty(), "{path}: {:?}", r.caveats);
    }
    // two instance levels above the call define `g`, the top level does
    // not: GLOBAL takes the outer one (golden `func_two_levels_global`),
    // LOCAL the nearer one (golden `ovr_self_combo`); a call in an `X`-line
    // override uses the new instance's scope (LOCAL: `cf`'s `f`, golden
    // `func_three_local`)
    for mode in ["global", "local"] {
        let (_d, net) = load_text(
            &format!("funcs_levels_{mode}"),
            &format!(
                "* t\n.option parhier={mode}\n.param f(x)='x*2'\nv1 1 0 1\n\
                 .subckt a n1 n2\n.param g(x)='x+1'\nxb n1 n2 b\n.ends\n\
                 .subckt b n1 n2\n.param g(x)='x+2'\nxc n1 n2 c\n.ends\n\
                 .subckt c n1 n2\nrg n1 n2 'g(10)'\n.ends\n\
                 .subckt cf n1 n2 w=1\n.param f(x)='x*3'\nrw n1 n2 w\n.ends\n\
                 x1 1 0 a\nx2 1 0 cf w='f(1)'\n.end\n"
            ),
        );
        let want = if mode == "local" { 12.0 } else { 11.0 };
        assert_eq!(value(&net, "x1.xb.xc.rg", "r"), want, "{mode}");
        let want = if mode == "local" { 3.0 } else { 2.0 };
        assert_eq!(value(&net, "x2", "w"), want, "{mode}");
    }
    // the funcs golden case: a two-argument function
    assert_eq!(value(&golden("funcs"), "rf", "r"), 7.0);
}

/// Under LOCAL a call takes the nearest function definition up its
/// instance path, except when an instance that HSPICE creates before it
/// evaluated the same text and took the top-level one (golden
/// `func_scope_local`, `func_sticky_local`, `func_sticky_ovr_local`): then
/// the answer gives the top-level value, with a caveat that names that
/// instance.
#[test]
fn function_creation_order() {
    for (case, path, first) in [
        ("func_scope_local", "x1.xl.rl", "`xt`"),
        ("func_sticky_local", "x1.xl.rc", "`x0.xl`"),
    ] {
        let ep = golden(case).resolve_element(path).unwrap();
        let r = param(&ep, "r");
        assert_eq!(r.value, Some(2000.0), "{case}");
        assert!(caveats_hold(r, first), "{case}: {:?}", r.caveats);
        let f: Vec<&str> = r
            .chain
            .iter()
            .filter(|s| s.kind == StepKind::ParamFunction)
            .map(|s| s.scope.as_str())
            .collect();
        assert_eq!(f, [""], "{case}: the top-level f");
    }
    // the instance created first takes its parent's f, with no caveat
    let net = golden("func_sticky_local");
    let ep = net.resolve_element("x3.xl.rd").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(3000.0));
    assert!(r.caveats.is_empty(), "{:?}", r.caveats);
    // a deeper instance created later: `x2.xm.xl` (no f above) comes after
    // `x1.xl` (under cf), so x1.xl keeps cf's f
    let (_d, net) = load_text(
        "func_order",
        "* t\n.option parhier=local\n.param f(x)='x*2'\nv1 1 0 1\n\
         .subckt leaf a b\nrl a b 'f(1)'\n.ends\n\
         .subckt cf a b\n.param f(x)='x*3'\nxl a b leaf\n.ends\n\
         .subckt m a b\nxl a b leaf\n.ends\n.subckt w a b\nxm a b m\n.ends\n\
         x2 1 0 w\nx1 1 0 cf\n.end\n",
    );
    assert_eq!(value(&net, "x1.xl.rl", "r"), 3.0);
    assert_eq!(value(&net, "x2.xm.xl.rl", "r"), 2.0);
    // the unit is the text (golden `func_sticky_ovr_local`): a `.subckt`
    // default that the `X` line of the first instance overrides does not
    // count (x1.xl.rd); the override text of one `X` line counts for the
    // instances it makes (x3.xm.xl.ro, also on the `X` line itself); any
    // earlier instance counts, not only the first (cf6, then w6, then cf6)
    let net = golden("func_sticky_ovr_local");
    for (path, want, first) in [
        ("x1.xl.rd", 3000.0, None),
        ("x3.xm.xl.ro", 2000.0, Some("`x2.xm.xl`")),
        ("x4.xl.rb", 3000.0, None),
        ("x6.xl.rb", 2000.0, Some("`x5.xl`")),
    ] {
        let ep = net.resolve_element(path).unwrap();
        let r = param(&ep, "r");
        assert_eq!(r.value, Some(want), "{path}");
        match first {
            Some(f) => assert!(caveats_hold(r, f), "{path}: {:?}", r.caveats),
            None => assert!(r.caveats.is_empty(), "{path}: {:?}", r.caveats),
        }
    }
    assert_eq!(value(&net, "x3.xm.xl", "v"), 2000.0);
    // two `X` lines with one override text count separately (x5.xl.ro); a
    // body `.param` and a `.subckt` default count (golden
    // `rcl_quoted_sticky_local`)
    let net = golden("rcl_quoted_sticky_local");
    let ep = net.resolve_element("x5.xl.ro").unwrap();
    assert!(param(&ep, "r").caveats.is_empty(), "{:?}", ep.params);
    for (path, first) in [("x1.xl.rp", "`x0.xl`"), ("x3.xl.rh", "`x2.xl`")] {
        let ep = net.resolve_element(path).unwrap();
        let r = param(&ep, "r");
        assert_eq!(r.value, Some(2000.0), "{path}");
        assert!(caveats_hold(r, first), "{path}: {:?}", r.caveats);
    }
}

/// The creation-order check of `.param` functions reads at most 4000000
/// `X` lines in one search (src/hier/order.h kMaxOrderLines); after that,
/// a call takes the nearest definition with a caveat. Many functions over
/// a wide top level answer in time.
#[test]
fn function_creation_order_bounded() {
    let deck = |distinct: bool| {
        let mut s =
            String::from("* t\n.option parhier=local\nv1 1 0 1\n.subckt w a b\nrw a b 1\n.ends\n");
        let calls: Vec<String> = (0..200).map(|i| format!("f{i}(1)")).collect();
        for i in 0..200 {
            s.push_str(&format!(".param f{i}(x)='x*2'\n"));
        }
        s.push_str(&format!(
            ".subckt leaf a b\nrl a b '{}'\n.ends\n.subckt mid a b\nxl a b leaf\n.ends\n.subckt cf a b\n",
            calls.join("+")
        ));
        for i in 0..200 {
            s.push_str(&format!(".param f{i}(x)='x*3'\n"));
        }
        s.push_str("xm a b mid\n.ends\n");
        if distinct {
            for i in 0..200 {
                s.push_str(&format!(".subckt u{i} a b\n.param f{i}(x)='x*5'\n.ends\n"));
            }
        }
        for k in 0..25_000 {
            s.push_str(&format!("xw{k} 1 0 w\n"));
        }
        s.push_str("xc 1 0 cf\n.end\n");
        s
    };
    for distinct in [false, true] {
        let (_d, net) = load_text(&format!("bounded_{distinct}"), &deck(distinct));
        let start = std::time::Instant::now();
        let ep = net.resolve_element("xc.xm.xl.rl").unwrap();
        let took = start.elapsed();
        let r = param(&ep, "r");
        assert_eq!(r.value, Some(600.0), "{distinct}");
        // the engine bounds each search, not one call: no search here
        // reads more than kMaxOrderLines `X` lines
        assert!(
            !caveats_hold(r, "more than 4000000"),
            "{distinct}: {:?}",
            r.caveats
        );
        assert!(took.as_secs() < 10, "{took:?}");
    }
}

/// A call in a function body takes the nearest definition, with no
/// creation-order rule (golden `sticky_lazy_local`: x5.xc.rh, x7.xc.rk).
/// The other forms of the probe: a body `.param` that the `X` line of the
/// first instance overrides does not count (x1.xl.rp), a body `.param` or
/// a ternary branch that the first instance does not use counts (x9.xl.ru,
/// x3.xl.rq), and an argument hides a parameter of the same name (r11,
/// x10.ry, x12.rz; golden `func_global_more` under GLOBAL).
#[test]
fn function_body_nearest() {
    let net = golden("sticky_lazy_local");
    for (path, want, first) in [
        ("x5.xc.rh", 3000.0, None),
        ("x7.xc.rk", 3000.0, None),
        ("x1.xl.rp", 3000.0, None),
        ("x3.xl.rq", 2000.0, Some("`x2.xl`")),
        ("x9.xl.ru", 2000.0, Some("`x8.xl`")),
        ("r11", 3000.0, None),
        ("x10.ry", 3000.0, None),
        ("x12.rz", 5000.0, None),
    ] {
        let ep = net.resolve_element(path).unwrap();
        let r = param(&ep, "r");
        assert_eq!(r.value, Some(want), "{path}");
        match first {
            Some(f) => assert!(caveats_hold(r, f), "{path}: {:?}", r.caveats),
            None => assert!(r.caveats.is_empty(), "{path}: {:?}", r.caveats),
        }
    }
    // the body of `h` uses `cf3`'s `f`: a chain step of `f` in `x5`
    let ep = net.resolve_element("x5.xc.rh").unwrap();
    let f: Vec<&str> = param(&ep, "r")
        .chain
        .iter()
        .filter(|s| s.kind == StepKind::ParamFunction && s.name == "f")
        .map(|s| s.scope.as_str())
        .collect();
    assert_eq!(f, ["x5"]);
    let net = golden("func_global_more");
    for (path, want) in [
        ("x1.rk", 9000.0),
        ("r2", 3000.0),
        ("x3.ry", 5000.0),
        ("x4.xc.rc", 3000.0),
        ("x5.xh.xk.rh", 3000.0),
        ("x6.xm.xk.rq", 4000.0),
    ] {
        assert_eq!(value(&net, path, "r"), want, "{path}");
    }
}

/// A `.param` function with the name of a built-in function hides it where
/// it is visible, and the built-in is used elsewhere (golden
/// `func_shadow_top`, `func_shadow_sub`, `func_shadow_scope`). The instance
/// that HSPICE creates first among those that evaluate a text decides the
/// kind of function for the later ones: x2.xk.rk uses the built-in after
/// x4.rk did, and x8.xk.rk2, which finds no `.param` `sgn` after x7.xk.rk2
/// used one, makes HSPICE reject the deck (golden `func_shadow_more`,
/// `func_shadow_more_local`; x7.xk.rk2 gets a caveat). A call in a function
/// body takes the nearest `.param` function, else the built-in, with no
/// such rule (golden `builtin_body_global`, `builtin_body_global_rev`,
/// `builtin_local`: (4)), and with a top-level `.param` function of the
/// name, the rule of `func_sticky_local` applies under LOCAL
/// (`builtin_local`: (1), (2)).
#[test]
fn builtin_function_names() {
    assert_eq!(value(&golden("func_shadow_top"), "r1", "r"), 3000.0);
    assert_eq!(value(&golden("func_shadow_sub"), "x1.rs", "r"), 7000.0);
    for case in [
        "func_shadow_scope",
        "func_shadow_more",
        "func_shadow_more_local",
    ] {
        let net = golden(case);
        for (path, want) in [
            ("x1.rm", 16000.0),
            ("x2.rs", 7000.0),
            ("r3", 1000.0),
            ("x4.rk", 1000.0),
            ("r5", 4000.0),
            ("x6.rd", 8000.0),
        ] {
            let ep = net.resolve_element(path).unwrap();
            let r = param(&ep, "r");
            assert_eq!(r.value, Some(want), "{case}: {path}");
            assert!(r.caveats.is_empty(), "{case}: {path}: {:?}", r.caveats);
        }
        let ep = net.resolve_element("x2.xk.rk").unwrap();
        let r = param(&ep, "r");
        assert_eq!(r.value, Some(1000.0), "{case}");
        assert!(caveats_hold(r, "`x4`"), "{case}: {:?}", r.caveats);
        if case == "func_shadow_scope" {
            continue;
        }
        // x7.xk.rk2 keeps its value, with a caveat: a later instance of
        // the text makes HSPICE reject the deck
        let ep = net.resolve_element("x7.xk.rk2").unwrap();
        let r = param(&ep, "r");
        assert_eq!(r.value, Some(7000.0), "{case}");
        assert!(
            caveats_hold(r, "HSPICE rejects this deck") && caveats_hold(r, "`x8.xk`"),
            "{case}: {:?}",
            r.caveats
        );
        let ep = net.resolve_element("x8.xk.rk2").unwrap();
        let why = unresolved(param(&ep, "r"));
        assert!(
            why.contains("rejects") && why.contains("a later one finds none"),
            "{case}: {why}"
        );
    }
    // with no `.param` function of the name anywhere, the built-in; in a
    // function body, the nearest `.param` function, else the built-in
    let (_d, net) = load_text(
        "builtin_body",
        "* t\n.param g(x)='max(x,3)*1k'\nv1 1 0 1\nr1 1 0 'max(1,2)*1k'\n\
         .subckt cm a b\n.param max(a,b)='a+b'\nrm a b 'g(1)'\n.ends\nx1 1 0 cm\n.end\n",
    );
    assert_eq!(value(&net, "r1", "r"), 2000.0);
    assert_eq!(value(&net, "x1.rm", "r"), 3000.0);
    for (case, path, want, caveat) in [
        ("builtin_body_global", "x1.xc.rh", 1000.0, None),
        ("builtin_body_global", "x2.xc.rh", 7000.0, None),
        ("builtin_body_global", "x3.r3", 1000.0, None),
        ("builtin_body_global", "r4", 4000.0, None),
        ("builtin_body_global", "r5", 3000.0, None),
        ("builtin_body_global", "x7.rd", 12000.0, None),
        ("builtin_body_global_rev", "x1.xc.rh", 7000.0, None),
        ("builtin_body_global_rev", "x2.xc.rh", 1000.0, None),
        ("builtin_local", "x2.xk.rk", 2000.0, Some("`x1.xk`")),
        ("builtin_local", "x3.xk.rk2", 7000.0, None),
        ("builtin_local", "x4.xk.rk2", 2000.0, None),
        ("builtin_local", "x6.xk.ra", 1000.0, Some("`x5`")),
        ("builtin_local", "x7.xc.rh", 1000.0, None),
        ("builtin_local", "x8.xc.rh", 6000.0, None),
    ] {
        let ep = golden(case).resolve_element(path).unwrap();
        let r = param(&ep, "r");
        assert_eq!(r.value, Some(want), "{case}: {path}");
        match caveat {
            Some(c) => assert!(caveats_hold(r, c), "{case}: {path}: {:?}", r.caveats),
            None => assert!(r.caveats.is_empty(), "{case}: {path}: {:?}", r.caveats),
        }
    }
}

/// The built-in functions that HSPICE P-2019.06 computes in a `.param`
/// (`ln`, `round`, ...), and a `.param` function of the same name hides one.
#[test]
fn more_builtin_functions() {
    let (_d, net) = load_text(
        "more_builtins",
        "* t\n.model n nmos level=54\n.param a='round(2.5)*1u' b='ln(2)'\n\
         .param trunc(x)='x*10' c='trunc(2.5)'\nM1 d g 0 0 n l=a w=1u\nV1 d 0 1\n.end\n",
    );
    approx(value(&net, "m1", "l"), 3e-6);
    // HSPICE prints ln(2) = 6.9314718056e-01
    approx(
        net.resolve_param("", "b").unwrap().value.unwrap(),
        std::f64::consts::LN_2,
    );
    assert_eq!(net.resolve_param("", "c").unwrap().value, Some(25.0));
    // `limit` is a statistical function: its nominal value in a `.param`, and
    // HSPICE stops on it inside an expression ("cannot be defined in
    // expressions directly", as for `agauss`)
    let (_d, net) = load_text(
        "limit_func",
        "* t\n.param pl=limit(1k,0.1k)\nr1 1 0 pl\nr2 1 0 'limit(1k,0.1k)'\nv1 1 0 1\n.end\n",
    );
    let ep = net.resolve_element("r1").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(1000.0));
    assert!(caveats_hold(r, "`limit`"), "{:?}", r.caveats);
    let ep = net.resolve_element("r2").unwrap();
    let why = unresolved(param(&ep, "r"));
    assert!(why.contains("limit") && why.contains("directly"), "{why}");
}
