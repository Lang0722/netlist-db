//! `temper`, `.temp`, `.option tnom` and TC values at a temperature that is
//! not TNOM; `time` and `hertz` at `.op`.

use crate::common::{expected_in, load_text, repo};
use crate::{approx, caveats_hold, golden, param, value};
use netlist_query::{Page, StepKind};

/// `temper` is the first `.temp` value, else 25, with a caveat (golden
/// `temper`, `temper_default`).
#[test]
fn temper_value_and_caveat() {
    for (case, t) in [("temper", 50.0), ("temper_default", 25.0)] {
        let net = golden(case);
        for path in ["r1", "r2"] {
            let ep = net.resolve_element(path).unwrap();
            let r = param(&ep, "r");
            assert_eq!(r.value, Some(100.0 + t), "{case} {path}");
            assert!(
                r.caveats
                    .iter()
                    .any(|c| c.contains("temper") && c.contains(&format!("{t}"))),
                "{case} {path}: {:?}",
                r.caveats
            );
            assert!(r.chain.iter().any(|s| s.kind == StepKind::Builtin));
        }
    }
}

/// `temper`: the first `.temp` value (any spelling that HSPICE reads as
/// `.temp`), else the last `.option tnom` number, else 25 (decks
/// `t_tnom_op`, `p_option_tnom`, `ab_temp_*`).
#[test]
fn temper_spellings_and_tnom() {
    let deck = |opt: &str| {
        format!(
            "* t\n{opt}\n.model n nmos level=54\nM1 d g 0 0 n l='(1+temper/100)*1u' w=1u\nV1 d 0 1\n.end\n"
        )
    };
    for (name, opt, l) in [
        ("tnom50", ".option tnom=50", 1.5e-6),
        ("tnom27", ".options tnom=27", 1.27e-6),
        ("temperature", ".temperature 75", 1.75e-6),
        ("te", ".te 75", 1.75e-6),
        ("temp_tnom", ".temp 75\n.option tnom=50", 1.75e-6),
    ] {
        let (_d, net) = load_text(name, &deck(opt));
        let ep = net.resolve_element("m1").unwrap();
        let p = param(&ep, "l");
        approx(p.value.unwrap(), l);
        if name.starts_with("tnom") {
            assert!(caveats_hold(p, "`.option tnom`"), "{name}: {:?}", p.caveats);
        }
    }
    // HSPICE: with `.option tnom=27` and no `.temp`, the run is at 27, so a
    // TC changes nothing and R1 is 1k
    let (_d, net) = load_text(
        "tc_tnom27",
        "* t\n.option tnom=27\nv1 a 0 1\nR1 a 0 1k tc1=0.004\n.op\n.end\n",
    );
    let ep = net.resolve_element("r1").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(1000.0));
    assert!(!caveats_hold(r, "992"), "{:?}", r.caveats);
    // TNOM and the run temperature come from one `.option tnom`: the last
    // top-level one with a number, as the model selector reads it
    let (_d, net) = load_text(
        "tc_tnom_expr",
        "* t\n.option tnom=30\n.option tnom='20+7'\nv1 a 0 1\nR1 a 0 1k tc1=0.004\n.op\n.end\n",
    );
    let ep = net.resolve_element("r1").unwrap();
    let r = param(&ep, "r");
    assert!(!caveats_hold(r, "TC1/TC2 are set"), "{:?}", r.caveats);
}

/// `.temp` values are split at commas, and a `$` right after the number
/// starts a comment. HSPICE P-2019.06 runs each of these at 50 first.
#[test]
fn temp_value_forms() {
    for (name, line, more) in [
        ("comma", ".temp 50,75", true),
        ("comma_space", ".temp 50, 75", true),
        ("comma_end", ".temp 50,", false),
        ("dollar_tight", ".temp 50$room", false),
        ("dollar_space", ".temp 50 $room", false),
    ] {
        let (_d, net) = load_text(
            name,
            &format!("* t\n{line}\n.param pt='temper*1u'\nR1 1 0 1k\n.end\n"),
        );
        let p = net.resolve_param("", "pt").unwrap();
        approx(p.value.unwrap(), 50e-6);
        assert_eq!(
            caveats_hold(&p, "more than one temperature"),
            more,
            "{name}: {:?}",
            p.caveats
        );
        let d = net.diagnostics(None, &Page::default()).unwrap();
        assert!(
            d.items.iter().all(|x| x.code != "temp_not_read"),
            "{name}: {:?}",
            d.items
        );
    }
}

/// `time` and `hertz` with no definition read 0 in a value, as HSPICE gives
/// them at `.op` (decks `p_time_in_expr`, `sv_hertz*`). A `.param` of the
/// name wins.
#[test]
fn time_and_hertz_read_zero() {
    let (_d, net) = load_text(
        "time_hertz",
        "* t\n.model n nmos level=54\n.param b='time+1u' h='hertz+2u'\n\
         M2 d g 0 0 n l=b w=h\nV1 d 0 1\n.end\n",
    );
    let ep = net.resolve_element("m2").unwrap();
    for (key, want) in [("l", 1e-6), ("w", 2e-6)] {
        let p = param(&ep, key);
        approx(p.value.unwrap(), want);
        assert!(caveats_hold(p, "`.op`"), "{key}: {:?}", p.caveats);
    }
    let (_d, net) = load_text(
        "time_param",
        "* t\n.param time=2u b='time+1u'\nR1 1 0 1k\n.end\n",
    );
    approx(net.resolve_param("", "b").unwrap().value.unwrap(), 3e-6);
}

/// The other 8b-G probes and the probes of the seventh review that agree
/// with the tool: TNOM, `dtemp=` and `scale=` with a TC (golden
/// `tc_tnom_dtemp`), the `.op` value of a swept parameter (`sweep_op`),
/// and a body `.param` that names itself under GLOBAL
/// (`body_self_ref_global`).
#[test]
fn golden_tc_and_sweep_probes() {
    let net = golden("tc_tnom_dtemp");
    let exp = expected_in(&repo("golden/cases/tc_tnom_dtemp"));
    for (name, tc) in exp["extra"]["tc"].as_object().unwrap() {
        let ep = net.resolve_element(name).unwrap();
        for (k, w) in tc.as_object().unwrap() {
            approx(param(&ep, k).value.unwrap(), w.as_f64().unwrap());
        }
        let op = exp["resistors"]
            .as_array()
            .unwrap()
            .iter()
            .find(|r| r["path"] == name.as_str())
            .unwrap()["value"]
            .as_f64()
            .unwrap();
        let r = param(&ep, "r");
        if name == "r6" {
            // `dtemp=-75` puts the element at TNOM: the `.op` value is the
            // value as written
            approx(op, 1000.0);
            assert!(!caveats_hold(r, "TC1/TC2"), "{:?}", r.caveats);
            continue;
        }
        // the `.op` value in the caveat (the listing rounds it to 5 digits)
        let adjusted = r.caveats.iter().find_map(|c| {
            let c = c.strip_prefix("TC1/TC2 are set")?;
            assert!(
                c.contains("TNOM 50") && c.contains("`tc_tnom_dtemp`"),
                "{c}"
            );
            let (_, rest) = c.split_once("dT^2) = ")?;
            rest.split(' ').next()?.parse::<f64>().ok()
        });
        match adjusted {
            Some(v) => approx(v, op),
            None => panic!("{name}: no caveat with the value {op}: {:?}", r.caveats),
        }
    }
    let ep = net.resolve_element("r2").unwrap();
    assert!(caveats_hold(param(&ep, "r"), "125 + DTEMP 20"));
    // the `.op` value of a swept parameter is the deck value
    let net = golden("sweep_op");
    for (name, want, via) in [
        ("r1", 2000.0, "`pv` is swept by .dc"),
        ("r2", 3000.0, "`pd` is swept by .tran"),
        ("r3", 4000.0, "`pv` is swept by .dc"),
    ] {
        let ep = net.resolve_element(name).unwrap();
        let r = param(&ep, "r");
        assert_eq!(r.value, Some(want), "{name}");
        assert!(
            r.caveats.iter().any(|c| c.contains(via)
                && c.ends_with("which is the `.op` value")
                && !c.contains("not probed")
                && !c.contains("before the sweep")),
            "{name}: {:?}",
            r.caveats
        );
    }
    let net = golden("body_self_ref_global");
    assert_eq!(net.summary().errors, 0);
    assert_eq!(value(&net, "x1.r1", "r"), 4.0);
    assert_eq!(value(&net, "x2.r1", "r"), 4.0);
}
