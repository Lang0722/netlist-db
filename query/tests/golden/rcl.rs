//! R, C and L lines: the value, TC1 and TC2, the model word, quoted values,
//! the element `scale=` and `.option scale`, and `dtemp=`.

use crate::common::{expected_in, load_text, repo};
use crate::{approx, caveats_hold, golden, has_param, param, unresolved, value};
use netlist_query::ElementParams;

/// The bare numbers after an R, C or L value are TC1, TC2 (golden
/// `res_tc_positional`, `cl_tc_positional`). The value is the element's
/// own value; at a temperature that is not TNOM, a caveat gives the
/// temperature-adjusted value, which `.op` prints.
#[test]
fn golden_rcl_tc() {
    // `rcl_name_first_cl`, `ind_name_model`: a parameter name in the C or
    // L value place, then numbers or a model name
    for (case, (group, key, at_temp)) in ["cl_tc_positional", "rcl_name_first_cl", "ind_name_model"]
        .into_iter()
        .flat_map(|case| {
            [
                ("capacitors", "c", "c_at_temp"),
                ("inductors", "l", "l_at_temp"),
            ]
            .map(|g| (case, g))
        })
    {
        let net = golden(case);
        let exp = expected_in(&repo(&format!("golden/cases/{case}")));
        let Some(group) = exp["extra"][group].as_object() else {
            continue;
        };
        for (name, want) in group {
            let ep = net.resolve_element(name).unwrap();
            approx(value(&net, name, key), want[key].as_f64().unwrap());
            for tc in ["tc1", "tc2"] {
                let w = want[tc].as_f64().unwrap();
                if w == 0.0 {
                    assert!(!has_param(&ep, tc), "{name} has {tc}");
                } else {
                    approx(param(&ep, tc).value.unwrap(), w);
                }
            }
            assert_eq!(ep.model.as_deref(), want["model"].as_str(), "{name}: model");
            let v = param(&ep, key);
            if want["tc1"].as_f64() != Some(0.0) {
                let adjusted = want[at_temp].as_f64().unwrap();
                let shown = format!("{adjusted:e}");
                assert!(
                    v.caveats
                        .iter()
                        .any(|c| c.contains("125") && c.contains(&shown)),
                    "{name}: no caveat with the value {shown} at 125: {:?}",
                    v.caveats
                );
            } else if case == "cl_tc_positional" {
                assert!(v.caveats.is_empty(), "{name}: {:?}", v.caveats);
            } else {
                assert!(!caveats_hold(v, "TC1/TC2"), "{name}: {:?}", v.caveats);
            }
        }
    }
    // the caveat of a name in the value place names the probe
    for (case, name, key) in [
        ("rcl_name_first_cl", "c1", "c"),
        ("rcl_name_first_cl", "c2", "c"),
        ("rcl_name_first_cl", "l1", "l"),
        ("rcl_name_first_cl", "l4", "l"),
        ("ind_name_model", "l2", "l"),
        ("ind_name_model", "l3", "l"),
    ] {
        let ep = golden(case).resolve_element(name).unwrap();
        let v = param(&ep, key);
        assert!(
            caveats_hold(v, &format!("golden `{case}`")) || caveats_hold(v, &format!("`{case}`)")),
            "{case} {name}: {:?}",
            v.caveats
        );
    }
    // the value at TNOM, and the `.op` value (adjusted to 125) in the
    // caveat; `rcl_param_tc` has a parameter name as the value, and
    // `rcl_tc_kw_after`, `rcl_kw_after_more` an `r=` after it (the value
    // at TNOM of each is `nominal_value`, or `r` in `tc`)
    for case in [
        "res_tc_positional",
        "rcl_param_tc",
        "rcl_tc_kw_after",
        "rcl_kw_after_more",
    ] {
        let net = golden(case);
        let exp = expected_in(&repo(&format!("golden/cases/{case}")));
        let nominal = exp["extra"]["nominal_value"].as_f64();
        for (name, tc) in exp["extra"]["tc"].as_object().unwrap() {
            let ep = net.resolve_element(name).unwrap();
            if let Some(nominal) = nominal {
                approx(param(&ep, "r").value.unwrap(), nominal);
            }
            assert_eq!(
                ep.params
                    .iter()
                    .filter(|p| p.name.starts_with("tc"))
                    .count(),
                tc.as_object()
                    .unwrap()
                    .keys()
                    .filter(|k| k.starts_with("tc"))
                    .count(),
                "{case} {name}: {:?}",
                ep.params
            );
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
            let shown = format!("{op}");
            let r = param(&ep, "r");
            assert!(
                r.caveats
                    .iter()
                    .any(|c| c.contains("125") && c.contains(&shown)),
                "{case} {name}: no caveat with the value {shown} at 125: {:?}",
                r.caveats
            );
        }
    }
    // no TC at 125: no caveat
    let net = golden("res_tc_positional");
    let ep = net.resolve_element("r5").unwrap();
    assert!(param(&ep, "r").caveats.is_empty());
    // TNOM from `.option tnom`: dT = 125 - 50
    let (_d, net) = load_text(
        "tnom",
        "* t\n.temp 125\n.option tnom=50\nv1 1 0 1\nr1 1 0 1k tc1=0.004\nr2 1 0 1k\n.end\n",
    );
    let ep = net.resolve_element("r1").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(1000.0));
    assert!(
        caveats_hold(r, "TNOM 50") && caveats_hold(r, "= 1300 "),
        "{:?}",
        r.caveats
    );
}

/// Two tokens after the R/C/L nodes: model and value when a `.model` of
/// the first word is visible, else value and TC1 (R, C, and L with a
/// number second) or value and model (L with a name second). One bare
/// name is a model when a `.model` of that name is visible.
#[test]
fn rcl_two_tokens() {
    let (_d, net) = load_text(
        "rcl",
        "* t\n.param rval=2k lval=3n\n.model rmod r\n.model lmod l level=3\nv1 1 0 1\n\
         r1 1 0 rval 0.004\nr2 1 0 rmod 5k\nr3 1 0 rmod\nr4 1 0 rval 0.004 1e-5\n\
         r5 1 0 rval 0.004 tc1=1e-3\nr6 1 0 nomodel r=3k\nr7 1 0 rval\nr8 1 0 rval r=3k\n\
         r9 1 0 rval 0.004 1e-5 3e-6 tc2=2e-5 r=3k\nl5 1 6 lval lmod2 0.004 l=5n\nl6 1 7 1n lmod l=5n\n\
         l1 1 2 lval lmod\nl2 1 3 1n lmod\nl3 1 4 lval 0.004\nl4 1 5 lmod 2n\n\
         c1 1 0 rval 0.004\n.end\n",
    );
    let ep = net.resolve_element("r1").unwrap();
    assert_eq!(param(&ep, "r").value, Some(2000.0));
    assert_eq!(param(&ep, "tc1").value, Some(0.004));
    assert_eq!(ep.model, None);
    assert!(caveats_hold(param(&ep, "r"), "rval"));
    let ep = net.resolve_element("r2").unwrap();
    assert_eq!(
        (param(&ep, "r").value, ep.model.as_deref()),
        (Some(5000.0), Some("rmod"))
    );
    let ep = net.resolve_element("r3").unwrap();
    assert!(unresolved(param(&ep, "r")).contains("rmod"));
    assert_eq!(ep.model.as_deref(), Some("rmod"));
    let ep = net.resolve_element("r4").unwrap();
    assert_eq!(param(&ep, "r").value, Some(2000.0));
    assert_eq!(param(&ep, "tc1").value, Some(0.004));
    assert_eq!(param(&ep, "tc2").value, Some(1e-5));
    let ep = net.resolve_element("r5").unwrap();
    assert_eq!(param(&ep, "tc1").value, Some(1e-3), "the keyword wins");
    assert!(!has_param(&ep, "tc2"));
    // a name in the value place, then `r=`: HSPICE uses the name and not
    // the `r=` (golden `rcl_kw_after_more`); an undefined name has no value
    let ep = net.resolve_element("r6").unwrap();
    assert!(unresolved(param(&ep, "r")).contains("nomodel"));
    assert_eq!(value(&net, "r7", "r"), 2000.0);
    let ep = net.resolve_element("r8").unwrap();
    assert_eq!(param(&ep, "r").value, Some(2000.0));
    assert!(caveats_hold(param(&ep, "r"), "`r=3k`"));
    // the numbers after the name are TC1, TC2 (golden `rcl_tc_kw_after`), a
    // keyword wins over the number in its place, a third has no place
    let ep = net.resolve_element("r9").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(2000.0));
    assert!(
        caveats_hold(r, "`3e-6`") && caveats_hold(r, "TC1 and TC2"),
        "{:?}",
        r.caveats
    );
    assert_eq!(param(&ep, "tc1").value, Some(0.004));
    assert_eq!(param(&ep, "tc2").value, Some(2e-5));
    assert_eq!(ep.params.len(), 3, "{:?}", ep.params);
    // L: a name, then a model name, then TC1, then `l=` (not probed);
    // a number before the model is replaced by `l=` (golden `elem_dup_kw`)
    let ep = net.resolve_element("l5").unwrap();
    assert_eq!(param(&ep, "l").value, Some(3e-9));
    assert_eq!(param(&ep, "tc1").value, Some(0.004));
    assert!(caveats_hold(param(&ep, "l"), "was probed for R only"));
    assert!(
        ep.caveats.iter().any(|c| c.contains("lmod2")),
        "{:?}",
        ep.caveats
    );
    let ep = net.resolve_element("l6").unwrap();
    assert_eq!(
        (param(&ep, "l").value, ep.model.as_deref()),
        (Some(5e-9), Some("lmod"))
    );
    let ep = net.resolve_element("l1").unwrap();
    assert_eq!(
        (param(&ep, "l").value, ep.model.as_deref()),
        (Some(3e-9), Some("lmod"))
    );
    let ep = net.resolve_element("l2").unwrap();
    assert_eq!(
        (param(&ep, "l").value, ep.model.as_deref()),
        (Some(1e-9), Some("lmod"))
    );
    let ep = net.resolve_element("l3").unwrap();
    assert_eq!(param(&ep, "l").value, Some(3e-9));
    assert_eq!(param(&ep, "tc1").value, Some(0.004));
    let ep = net.resolve_element("l4").unwrap();
    assert_eq!(
        (param(&ep, "l").value, ep.model.as_deref()),
        (Some(2e-9), Some("lmod"))
    );
    let ep = net.resolve_element("c1").unwrap();
    assert_eq!(param(&ep, "c").value, Some(2000.0));
    assert_eq!(param(&ep, "tc1").value, Some(0.004));
}

/// A parameter name as the R or C value, then the name of a visible model
/// card: HSPICE rejects the R line (golden `res_name_model`) and uses a
/// capacitance of 0 for C (golden `cap_name_model`).
#[test]
fn rc_name_then_model() {
    let ep = golden("res_name_model").resolve_element("r1").unwrap();
    assert!(unresolved(param(&ep, "r")).contains("third node"));
    assert_eq!(ep.model.as_deref(), Some("rmod"));
    assert!(!has_param(&ep, "tc1"), "{ep:?}");
    let ep = golden("cap_name_model").resolve_element("c1").unwrap();
    assert!(unresolved(param(&ep, "c")).contains("capacitance of 0"));
    assert_eq!(ep.model.as_deref(), Some("cmod"));
}

/// The numbers after a name value move one place on (golden
/// `rcl_param_tc`); a keyword `tc1=` or `tc2=` wins over the number in its
/// place, and params stay unique by name.
#[test]
fn rcl_name_value_tc_keywords() {
    let (_d, net) = load_text(
        "tc_kw",
        "* t\n.param rval=2k\nv1 1 0 1\nr1 1 0 rval 0.004 1e-5 tc2=2e-5\n\
         r2 1 0 rval 0.004 1e-5 tc1=3e-3\nR3 1 0 R=1k\nr4 1 0 2k\n.end\n",
    );
    let names = |ep: &ElementParams| -> Vec<String> {
        ep.params
            .iter()
            .map(|p| p.name.to_ascii_lowercase())
            .collect()
    };
    let ep = net.resolve_element("r1").unwrap();
    assert_eq!(names(&ep), ["r", "tc1", "tc2"]);
    assert_eq!(param(&ep, "tc1").value, Some(0.004));
    assert_eq!(param(&ep, "tc2").value, Some(2e-5));
    let ep = net.resolve_element("r2").unwrap();
    assert_eq!(names(&ep), ["r", "tc1", "tc2"]);
    assert_eq!(param(&ep, "tc1").value, Some(3e-3));
    assert_eq!(param(&ep, "tc2").value, Some(1e-5));
    // the value is named `r`, whatever the deck's spelling of `R=`
    for path in ["r3", "r4"] {
        let ep = net.resolve_element(path).unwrap();
        assert_eq!(ep.params[0].name, "r", "{path}");
    }
}

/// A quoted expression in the place of the R, C or L value is the value,
/// and a later `r=`, `c=` or `l=` is not used (golden
/// `rcl_quoted_sticky_local`, `rcl_quoted_more`); a number there loses to
/// the keyword (golden `elem_dup_kw`). Not probed: the numbers after a
/// quoted value (TC1, TC2, as after a name), an L model after it, and a
/// quoted value after a model name.
#[test]
fn rcl_quoted_value() {
    let net = golden("rcl_quoted_more");
    for (path, key, want) in [
        ("r14", "r", 2000.0),
        ("r15", "r", 2000.0),
        ("c1", "c", 2e-12),
        ("c2", "c", 2e-12),
        ("l1", "l", 2e-9),
        ("l2", "l", 2e-9),
    ] {
        let ep = net.resolve_element(path).unwrap();
        let p = param(&ep, key);
        approx(p.value.unwrap(), want);
        assert!(
            caveats_hold(p, "rcl_quoted_more"),
            "{path}: {:?}",
            p.caveats
        );
    }
    assert_eq!(value(&net, "r15", "tc1"), 0.004);
    // a quoted C or L value that goes on on a `+` line (golden
    // `rcl_quoted_plus`: `cap eff` 6.0000p, `ind eff` 6.0000n)
    let net = golden("rcl_quoted_plus");
    approx(value(&net, "c1", "c"), 6e-12);
    approx(value(&net, "l1", "l"), 6e-9);
    let net = golden("rcl_quoted_sticky_local");
    assert_eq!(value(&net, "r10", "r"), 2000.0);
    assert_eq!(value(&net, "r13", "r"), 5000.0);
    let (_d, net) = load_text(
        "quoted_more",
        "* t\n.param rval=2k lval=2n cval=2p\n.model lmod l level=3\n.model cmod c\nv1 1 0 1\n\
         r1 1 0 'rval' 0.004 1e-5 r=5k\nl1 1 2 'lval' lmod 0.004 l=5n\nc1 1 0 cmod 'cval' c=5p\n.end\n",
    );
    let ep = net.resolve_element("r1").unwrap();
    assert_eq!(param(&ep, "r").value, Some(2000.0));
    assert_eq!(param(&ep, "tc1").value, Some(0.004));
    assert_eq!(param(&ep, "tc2").value, Some(1e-5));
    assert!(caveats_hold(
        param(&ep, "r"),
        "not probed after a quoted expression"
    ));
    let ep = net.resolve_element("l1").unwrap();
    assert_eq!(param(&ep, "l").value, Some(2e-9));
    assert_eq!(param(&ep, "tc1").value, Some(0.004));
    assert_eq!(ep.model.as_deref(), Some("lmod"));
    let ep = net.resolve_element("c1").unwrap();
    let c = param(&ep, "c");
    assert_eq!(c.value, Some(2e-12));
    assert!(caveats_hold(c, "after a model name"), "{:?}", c.caveats);
    // a quoted value that goes on on a `+` line, as `param_text` reads it
    // (golden `rcl_quoted_plus` pins the forms that HSPICE accepts); a `$`
    // inside the quotes is not a comment, and HSPICE rejects the deck
    // (golden `rcl_quoted_dollar`)
    let (_d, net) = load_text(
        "quoted_plus",
        "* t
.param rval=2k
v1 1 0 1
r3 1 0 'rval\n+ *3' r=5k
r4 1 0 'rval $ c\n+ *2' tc1=0.004 r=5k
.end
",
    );
    assert_eq!(value(&net, "r3", "r"), 6000.0);
    let ep = net.resolve_element("r4").unwrap();
    assert!(
        unresolved(param(&ep, "r")).contains("`$` inside quotes"),
        "{ep:?}"
    );
    assert_eq!(value(&net, "r4", "tc1"), 0.004);
}

/// The element `scale=` multiplies the R, C and L value (golden
/// `src_delay_scale`, `elem_scale_cl`); `.option scale` gives a caveat on
/// geometric parameters only, not on an inductor's inductance.
#[test]
fn element_scale() {
    let net = golden("elem_scale_cl");
    let exp = expected_in(&repo("golden/cases/elem_scale_cl"));
    for (group, key, eff) in [
        ("capacitors", "c", "cap_eff"),
        ("inductors", "l", "ind_eff"),
    ] {
        for (name, want) in exp["extra"][group].as_object().unwrap() {
            let ep = net.resolve_element(name).unwrap();
            let v = param(&ep, key);
            approx(v.value.unwrap(), want[eff].as_f64().unwrap());
            assert!(caveats_hold(v, "scale=3"), "{name}: {:?}", v.caveats);
        }
    }
    let ep = golden("src_delay_scale").resolve_element("r6").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(2000.0));
    assert!(r.chain.iter().any(|s| s.name.eq_ignore_ascii_case("scale")));
    // with TC1 at 125, the TC caveat uses the scaled value; with a model
    // card, the value is still multiplied (neither probed)
    let (_d, net) = load_text(
        "scale_tc",
        "* t\n.temp 125\n.model rm r\nv1 1 0 1\nr1 1 0 1k scale=2 tc1=0.004\nr2 1 0 rm 1k scale=2\n.end\n",
    );
    let ep = net.resolve_element("r1").unwrap();
    let r = param(&ep, "r");
    assert_eq!(r.value, Some(2000.0));
    assert!(caveats_hold(r, "= 2800 "), "{:?}", r.caveats);
    let ep = net.resolve_element("r2").unwrap();
    let r = param(&ep, "r");
    assert_eq!((r.value, ep.model.as_deref()), (Some(2000.0), Some("rm")));
    assert!(caveats_hold(r, "model"), "{:?}", r.caveats);
    let (_d, net) = load_text(
        "scale_more",
        "* t\n.option scale=1e-6\nv1 1 0 1\nr1 1 0 1k scale=sx\nl1 1 2 3n\nr2 2 0 1k l=2 w=1\n.end\n",
    );
    let ep = net.resolve_element("r1").unwrap();
    assert!(unresolved(param(&ep, "r")).contains("scale"));
    let ep = net.resolve_element("l1").unwrap();
    assert!(param(&ep, "l").caveats.is_empty(), "{:?}", ep);
    let ep = net.resolve_element("r2").unwrap();
    for name in ["l", "w"] {
        assert!(caveats_hold(param(&ep, name), "option scale"), "{name}");
    }
}

/// `.option scale` gives a caveat on the geometric parameters; `dtemp=`
/// on a line with TC1 gives the TC caveat at TNOM too; a duplicate
/// `.subckt` on the path gives a caveat (HSPICE rejects the deck, golden
/// `dup_subckt`).
#[test]
fn scale_dtemp_and_duplicate_caveats() {
    let (_d, net) = load_text(
        "scale",
        "* t\n.option scale=1e-6\n.model nch nmos level=1\nv1 1 0 1\n\
         m1 1 1 0 0 nch w=2 l=1 m=2\nr1 1 0 1k tc1=1e-3 dtemp=10\nr2 1 0 1k tc1=1e-3\n.end\n",
    );
    let ep = net.resolve_element("m1").unwrap();
    for name in ["w", "l"] {
        assert!(caveats_hold(param(&ep, name), "scale"), "{name}");
    }
    assert!(param(&ep, "m").caveats.is_empty());
    let ep = net.resolve_element("r1").unwrap();
    let r = param(&ep, "r");
    assert!(
        caveats_hold(r, "DTEMP 10") && caveats_hold(r, "= 1010 "),
        "{:?}",
        r.caveats
    );
    let ep = net.resolve_element("r2").unwrap();
    assert!(param(&ep, "r").caveats.is_empty());
    let (_d, net) = load_text(
        "dup",
        "* t\n.subckt inv a b\nr1 a b 1k\n.ends\n.subckt inv a b\nr1 a b 2k\n.ends\nx1 1 0 inv\n.end\n",
    );
    let ep = net.resolve_element("x1.r1").unwrap();
    // the last definition (design.md decision "Duplicate subckt")
    assert_eq!(param(&ep, "r").value, Some(2000.0), "the last definition");
    assert!(
        ep.caveats.iter().any(|c| c.contains("more than once")),
        "{:?}",
        ep.caveats
    );
}
