//! The evaluation of one value: cycles, depth and work limits, comparisons,
//! unparsed element letters, and the time of one answer on a big deck.

use crate::common::{close_golden, load, load_text, repo};
use crate::{approx, param, unresolved, value};

/// A name that refers to itself through other names is unresolved, with
/// the cycle in the reason; no number is given.
#[test]
fn cycle_unresolved() {
    let (_d, net) = load_text(
        "cycle",
        "* t\n.param a='b+1' b='a*2' c=3\nv1 1 0 1\nr1 1 0 a\nr2 1 0 c\n\
         .subckt s p q\n.param z='z+1'\nrz p q z\n.ends\nx1 1 0 s\n.end\n",
    );
    let ep = net.resolve_element("r1").unwrap();
    let why = unresolved(param(&ep, "r"));
    assert!(
        why.contains("cycle") && why.contains("a -> b -> a"),
        "{why}"
    );
    assert_eq!(value(&net, "r2", "r"), 3.0);
    let ep = net.resolve_element("x1.rz").unwrap();
    let why = unresolved(param(&ep, "r"));
    assert!(why.contains("z -> z"), "{why}");
    let p = net.resolve_param("", "b").unwrap();
    assert!(unresolved(&p).contains("cycle"));
}

/// A reference chain deeper than the limit is unresolved, not a stack
/// overflow; a long chain within the limit resolves.
#[test]
fn deep_chain_no_overflow() {
    let mut text = String::from("* t\n.param p0=1\n");
    for k in 1..5000 {
        text.push_str(&format!(".param p{k}='p{}+1'\n", k - 1));
    }
    text.push_str("v1 1 0 1\nr1 1 0 p4999\nr2 1 0 p50\n.end\n");
    let (_d, net) = load_text("deep", &text);
    let ep = net.resolve_element("r1").unwrap();
    let why = unresolved(param(&ep, "r"));
    assert!(why.contains("deep"), "{why}");
    assert_eq!(value(&net, "r2", "r"), 51.0);
}

/// The limits of one call: a value that needs more than 100000
/// evaluations has none (no hang, no unbounded memory); a failure at a
/// limit is not reused for a shallower use of the same name; a number out
/// of range has no value.
#[test]
fn limits_of_one_call() {
    let mut text = String::from("* t\n.param f0(x)='x'\n");
    for i in 1..=18 {
        text.push_str(&format!(
            ".param f{i}(x)='f{p}(2*x)+f{p}(2*x+1)'\n",
            p = i - 1
        ));
    }
    text.push_str("v1 1 0 1\nr1 1 0 'f18(1)'\nr2 1 0 'f10(1)'\n.end\n");
    let (_d, net) = load_text("budget", &text);
    let start = std::time::Instant::now();
    let ep = net.resolve_element("r1").unwrap();
    let why = unresolved(param(&ep, "r"));
    assert!(why.contains("100000"), "{why}");
    assert!(start.elapsed().as_secs() < 30, "{:?}", start.elapsed());
    // f10(1) = f0(1024) + … + f0(2047)
    assert_eq!(value(&net, "r2", "r"), f64::from((1024..2048).sum::<i32>()));
    let mut text = String::from("* t\n.param p0=1\n");
    for k in 1..=300 {
        text.push_str(&format!(".param p{k}='p{}+1'\n", k - 1));
    }
    // h1 = 1+1+…+1 (200 ones, height 200), h{k} = h{k-1}+1+…+1 (199
    // ones, height 200)
    let ones = |n: usize| vec!["1"; n].join("+");
    text.push_str(&format!(".param h1='{}'\n", ones(200)));
    for k in 2..=12 {
        text.push_str(&format!(".param h{k}='h{}+{}'\n", k - 1, ones(199)));
    }
    text.push_str(
        ".param big=1e400\nv1 1 0 1\nr1 1 0 p300 tc1=p100\n\
         r2 1 0 h8\nr3 1 0 h12\nr4 1 0 1e400\nr5 1 0 big\n.end\n",
    );
    let (_d, net) = load_text("limits", &text);
    let ep = net.resolve_element("r1").unwrap();
    assert!(unresolved(param(&ep, "r")).contains("deep"));
    assert_eq!(param(&ep, "tc1").value, Some(101.0), "not poisoned by r");
    // heights 8 × 200 = 1600: a value; 12 × 200 = 2400 > 2048: none
    assert_eq!(value(&net, "r2", "r"), f64::from(200 + 199 * 7));
    let ep = net.resolve_element("r3").unwrap();
    assert!(unresolved(param(&ep, "r")).contains("deep"));
    for path in ["r4", "r5"] {
        let ep = net.resolve_element(path).unwrap();
        let r = param(&ep, "r");
        assert!(unresolved(r).contains("out of range"), "{path}: {r:?}");
    }
}

/// An unparsed element letter has no resolved parameters.
#[test]
fn unparsed_letter_unresolved() {
    let (_d, net) = load_text(
        "letters",
        "* t\n.param g=2\nv1 1 0 1\ne1 2 0 1 0 2 max=g\nr1 2 0 1k\n.end\n",
    );
    let ep = net.resolve_element("e1").unwrap();
    assert!(ep.caveats.iter().any(|c| c.contains("not parsed")));
    for p in &ep.params {
        assert!(unresolved(p).contains("element type not parsed"));
    }
}

/// Two values within a relative 1e-13 are equal, for all six comparisons,
/// as the model selector reads them (decks `cmp_*`, `eq_edge`).
#[test]
fn compare_within_tolerance() {
    let (_d, net) = load_text(
        "cmp_near",
        "* t\n.model n nmos level=54\n.param fin=0.016u\n.subckt mac d g tw=1u\n\
         .param rv='(tw==0.048u)?1u:2u'\n.param low='(tw<=0.048u)?1u:2u'\n\
         M0 d g 0 0 n l=rv w=low\n.ends\nX1 d g mac tw='fin*3'\nV1 d 0 1\n.end\n",
    );
    approx(value(&net, "x1.m0", "l"), 1e-6);
    approx(value(&net, "x1.m0", "w"), 1e-6);
    // 0.1*3 is 0.30000000000000004 in doubles
    let (_d, net) = load_text(
        "cmp_six",
        "* t\n.param a='0.1*3' b=0.3\n\
         .param c_lt='a<b' c_le='a<=b' c_gt='a>b' c_ge='a>=b' c_eq='a==b' c_ne='a!=b'\n\
         .param c_tiny='1e-300==0'\nR1 1 0 1k\n.end\n",
    );
    for (name, want) in [
        ("c_lt", 0.0),
        ("c_le", 1.0),
        ("c_gt", 0.0),
        ("c_ge", 1.0),
        ("c_eq", 1.0),
        ("c_ne", 0.0),
        // no absolute margin (deck `eq_edge`)
        ("c_tiny", 0.0),
    ] {
        assert_eq!(
            net.resolve_param("", name).unwrap().value,
            Some(want),
            "{name}"
        );
    }
}

/// The 1,000-cell × 102-device × 10-instance deck: one
/// `resolve_element` answers in < 10 ms (release build).
#[test]
#[ignore = "timing: run with --release -- --ignored"]
fn resolve_element_big_deck_fast() {
    let mut s = String::from(
        "* big deck\n.param l=0.1u wn=1u\n.model nch nmos level=1\n.model pch pmos level=1\n",
    );
    for k in 0..1000 {
        s.push_str(&format!(".subckt cell{k} a y vdd vss wn=1u\n"));
        for j in 0..34 {
            s.push_str(&format!("M{j} n{j} a vss vss nch W=wn L=l\n"));
            s.push_str(&format!("R{j} n{j} y {}k\n", j + 1));
            s.push_str(&format!("C{j} n{j} vss {}p\n", j + 1));
        }
        s.push_str(&format!(".ends cell{k}\n"));
    }
    for k in 0..1000 {
        for t in 0..10 {
            s.push_str(&format!("X{k}_{t} a{k} y{t} vdd 0 cell{k} wn=2u\n"));
        }
    }
    s.push_str(".op\n.end\n");
    let (_d, net) = load_text("big", &s);
    let start = std::time::Instant::now();
    let ep = net.resolve_element("x5_3.m7").unwrap();
    let took = start.elapsed();
    eprintln!("resolve_element(\"x5_3.m7\"): {took:?}");
    // GLOBAL: the top-level `.param wn=1u` beats the `X` override
    assert_eq!(param(&ep, "w").value, Some(1e-6));
    assert!(took.as_millis() < 10, "{took:?}");
}

/// `asin` and `acos` out of range give 0 with a caveat: HSPICE reads 0 with
/// the warning "Reset value of asin(  2.00) to zero" (decks
/// `eng_asin_range`, `eng_acos_range` of `scripts/hspice_kit/engines`).
#[test]
fn eng_asin_range() {
    let (_d, net) = load_text(
        "eng_asin_range",
        "* t\n.param z=0\n.param p0 = 'asin(2)' p1 = 'acos(-2)' p2 = 'asin(0.5)'\n\
         v0 n0 0 'p0'\nr0 n0 0 1k\n.end\n",
    );
    for (name, call) in [("p0", "`asin(2)`"), ("p1", "`acos(-2)`")] {
        let p = net.resolve_param("", name).unwrap();
        assert_eq!(p.value, Some(0.0), "{name}");
        assert!(
            p.caveats
                .iter()
                .any(|c| c.contains(call) && c.contains("HSPICE reads 0")),
            "{name}: {:?}",
            p.caveats
        );
    }
    let p = net.resolve_param("", "p2").unwrap();
    approx(p.value.unwrap(), 0.5f64.asin());
    assert!(p.caveats.is_empty(), "{:?}", p.caveats);
}

/// The query tool gives HSPICE's value on each deck of the engine kit
/// (`scripts/hspice_kit/engines`, HSPICE P-2019.06-SP1-1). In a deck, the
/// `.op` voltage of node `nN` is the value of `.param pN`. HSPICE rejects
/// `max` and `min` with other than two arguments, and there `pN` has no
/// value.
#[test]
fn engine_kit_values() {
    let cases: &[(&str, &[Option<f64>])] = &[
        ("eng_div_zero", &[Some(1e28)]),
        ("eng_zero_div_zero", &[Some(0.0)]),
        ("eng_tiny_true", &[Some(2.0), Some(1.0), Some(0.0)]),
        ("eng_lt_tol", &[Some(2.0), Some(2.0), Some(1.0)]),
        ("eng_exp_large", &[Some(5.5406e-6), Some(2.7703e-6)]),
        ("eng_exp_huge", &[Some(5.540e34)]),
        ("eng_log_zero", &[Some(-64.4724)]),
        ("eng_db_zero", &[Some(-560.0)]),
        ("eng_asin_range", &[Some(0.0)]),
        ("eng_acos_range", &[Some(0.0)]),
        ("eng_pow_zero_neg", &[Some(0.0)]),
        ("eng_pow_zero", &[Some(0.0), Some(0.0), Some(0.0)]),
        ("eng_max_three", &[None, None]),
        ("eng_max_one", &[None]),
    ];
    for &(deck, want) in cases {
        let net = load(repo(&format!("scripts/hspice_kit/engines/{deck}/deck.sp")));
        for (n, want) in want.iter().enumerate() {
            let p = net.resolve_param("", &format!("p{n}")).unwrap();
            // (the listing gives four or five digits)
            let same = match (p.value, want) {
                (Some(got), Some(want)) => got == *want || close_golden(got, *want),
                (got, want) => got == *want,
            };
            assert!(same, "{deck} p{n}: got {:?}, HSPICE {want:?}", p.value);
        }
    }
}
