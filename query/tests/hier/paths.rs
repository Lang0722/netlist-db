//! Instance paths in `element_info`: names with a `.`, the instance that
//! HSPICE gives a full name to when two share it (breadth-first creation
//! order), and the caveats on the path.

use crate::common::{expected, load, load_text, repo, with_code};
use crate::{info, problems};
use netlist_query::{ElementInfo, QueryError};

#[test]
fn path_with_dotted_instance_name() {
    let net = load(repo("tests/decks/top.sp"));
    let x = info(&net, "x0.aaa");
    assert_eq!(x.path, "x0.aaa");
    assert_eq!(x.kind, "instance");
    assert_eq!(x.def, "(top level)");
    assert_eq!(x.callee.as_deref(), Some("NHVT11LL_CKT"));
    assert_eq!(x.binds_to, None);
    assert!(x.loc.file.ends_with("top.sp"), "{:?}", x.loc);
    assert_eq!(x.loc.line, 3);
    let w: Vec<(&str, &str)> = x
        .params
        .iter()
        .map(|p| (p.name.as_str(), p.text.as_str()))
        .collect();
    assert_eq!(w, [("W", "0.135u"), ("L", "40.00n")]);
    // any letter case
    assert_eq!(info(&net, "X0.AAA").path, "x0.aaa");
    // from an included file
    assert_eq!(info(&net, "x0.bbb").loc.line, 1);
    // no definition of NHVT11LL_CKT: one diagnostic per X line
    assert_eq!(with_code(&net, "unresolved_subckt").len(), 3);
}

#[test]
fn path_first_created_match() {
    let (_deck, net) = load_text(
        "longest",
        "* t\n\
         .subckt cell a\n\
         r2 a 0 1\n\
         r9 a 0 9\n\
         .ends\n\
         .subckt other a\n\
         r5 a 0 5\n\
         .ends\n\
         x1 1 cell\n\
         x1.r2 1 other\n",
    );
    // `x1.r2` names the top-level instance `x1.r2` and the `r2` of `x1`:
    // HSPICE finds an element by splitting its path at the last `.` (golden
    // `elem_dotted_name_collision`), so the device `r2` of `x1` wins, with
    // a caveat
    let x = info(&net, "x1.r2");
    assert_eq!((x.def.as_str(), x.kind.as_str()), ("cell", "resistor"));
    assert!(
        x.caveats.iter().any(|c| c.contains("names 2 elements")),
        "{:?}",
        x.caveats
    );
    // as a scope, the path is the instance
    if let Err(QueryError::BadArgument(msg)) = net.resolve_param("x1.r2", "nosuch") {
        assert!(!msg.contains("not a subckt instance"), "{msg}");
    }
    assert_eq!(info(&net, "x1.r2.r5").def, "other");
    // `x1.r9` names no top-level element: x1, then r9 in `cell`
    assert_eq!(info(&net, "x1.r9").def, "cell");
    // not found: the suggestions are close names in that scope
    match net.element_info("x1.r3") {
        Err(QueryError::NotFound {
            what, suggestions, ..
        }) => {
            assert_eq!(what, "element");
            assert!(suggestions.contains(&"x1.r2".to_owned()), "{suggestions:?}");
        }
        other => panic!("{other:?}"),
    }
    // a path cannot go on below a device
    assert!(matches!(
        net.element_info("x1.r9.foo"),
        Err(QueryError::BadArgument(_))
    ));
    // the root is not an element
    assert!(matches!(
        net.element_info(""),
        Err(QueryError::BadArgument(_))
    ));
}

#[test]
fn golden_hier_dotted_names() {
    // instance names with `.`: the top level has `x0.xm` (cell3) and `x0`
    // (wrap), and wrap holds `xm.n` (cell3). HSPICE lists `x0.xm.n`
    // (cell3, x0.xm.n.rc=3): the instance `x0.xm.n` is wrap's `xm.n` under
    // `x0`, as `x0.xm` (cell3) has no `n`
    let net = load(repo("golden/cases/hier_dotted_names/deck.sp"));
    let want = expected("hier_dotted_names");
    let resistors = want["resistors"].as_array().unwrap();
    assert_eq!(resistors.len(), 10);
    for r in resistors {
        let path = r["path"].as_str().unwrap();
        let e = info(&net, path);
        assert_eq!(e.kind, "resistor", "{path}");
        assert_eq!(e.path, path);
        let value = e
            .params
            .iter()
            .find(|p| p.name == "r")
            .map(|p| p.text.parse::<f64>().unwrap());
        assert_eq!(value, r["value"].as_f64(), "{path}");
    }
    let rc = info(&net, "x0.xm.n.rc");
    assert_eq!(rc.def, "cell3");
    let xmn = info(&net, "X0.XM.N");
    assert_eq!(xmn.path, "x0.xm.n");
    assert_eq!(xmn.def, "wrap");
    assert_eq!(xmn.binds_to.as_deref(), Some("cell3"));
    assert_eq!(info(&net, "x0.xm").def, "(top level)");
    assert_eq!(info(&net, "x0.xm.rc").def, "cell3");
    assert_eq!(info(&net, "x0.xq.rc").def, "cell");
    // no element: the error of the first instance with the longest full
    // name on the path
    match net.element_info("x0.xm.n.rq") {
        Err(QueryError::NotFound { suggestions, .. }) => {
            assert_eq!(suggestions, ["x0.xm.n.rc"]);
        }
        other => panic!("{other:?}"),
    }
    assert!(problems(&net).is_empty(), "{:#?}", problems(&net));
}

/// The `r` text of a resistor answer, as a number.
fn r_value(e: &ElementInfo) -> Option<f64> {
    e.params
        .iter()
        .find(|p| p.name == "r")
        .map(|p| p.text.parse::<f64>().unwrap())
}

#[test]
fn golden_hier_dotted_collision() {
    // two instances get one full name (instance names with a `.`). HSPICE
    // creates the instances breadth-first (level by level, then by parent,
    // then by line) and gives the full name to the first one; it lists the
    // later one as circuit `.` (golden/NOTES.md)
    for (case, first_def, shared) in [
        // the top-level `x0.xq` (level 1) before wrap's `xq` under `x0`
        ("hier_dotted_collision", "(top level)", "x0.xq"),
        // `x0.xa` (mid) comes first, but wrap's `xa.xb.xc` (level 2) is
        // created before mid2's `xc` (level 3)
        ("hier_dotted_collision_deep", "wrap", "x0.xa.xb.xc"),
        // level 2: the parent `x0` (wrap) comes before `x0.xa` (mid)
        ("hier_dotted_collision_order", "wrap", "x0.xa.xb"),
        // the same with the parents in the other order
        ("hier_dotted_collision_order_rev", "mid", "x0.xa.xb"),
        // level 2: the parent first, then the `X` line: wrap's second line
        // `xa.xb` comes before mid's first line `xb`
        ("hier_dotted_collision_xline_order", "wrap", "x0.xa.xb"),
    ] {
        let net = load(repo(&format!("golden/cases/{case}/deck.sp")));
        let want = expected(case);
        for r in want["resistors"].as_array().unwrap() {
            let path = r["path"].as_str().unwrap();
            let e = info(&net, path);
            assert_eq!(e.path, path, "{case}");
            assert_eq!(e.kind, "resistor", "{case}: {path}");
            assert_eq!(r_value(&e), r["value"].as_f64(), "{case}: {path}");
        }
        // the resistor of the later instance (circuit `.`) has no path:
        // its path names the resistor of the first instance
        let unnamed = want["extra"]["unnamed_circuit_resistors"]
            .as_array()
            .unwrap();
        assert_eq!(unnamed.len(), 1, "{case}");
        let e = info(
            &net,
            &format!("{shared}.{}", unnamed[0]["element"].as_str().unwrap()),
        );
        assert_ne!(r_value(&e), unnamed[0]["value"].as_f64(), "{case}");
        assert!(
            e.caveats
                .iter()
                .any(|c| c.contains("2 instances have the full name")),
            "{case}: {:?}",
            e.caveats
        );
        // the instance path names the first instance
        let x = info(&net, shared);
        assert_eq!(x.def, first_def, "{case}");
        assert!(
            x.caveats.iter().any(|c| c.contains(&format!("`{shared}`"))),
            "{case}: {:?}",
            x.caveats
        );
        assert!(problems(&net).is_empty(), "{case}: {:#?}", problems(&net));
        assert_eq!(
            Some(net.summary().expanded_instances.unwrap()),
            want["totals"]["subckt_instances"].as_u64(),
            "{case}"
        );
    }
    let net = load(repo("golden/cases/hier_dotted_collision_deep/deck.sp"));
    let rl = info(&net, "x0.xa.xb.xc.rl");
    assert_eq!(rl.def, "leafb");
    let xc = info(&net, "x0.xa.xb.xc");
    assert_eq!(
        (xc.def.as_str(), xc.binds_to.as_deref()),
        ("wrap", Some("leafb"))
    );
    assert_eq!(info(&net, "x0.xa.xb").binds_to.as_deref(), Some("mid2"));

    // below the later instance, the instances still get full names from
    // the shared one: `.print i(x0.xa.xb.xk.rk)` finds the `rk` of mid's
    // `xb` (cella) -> `xk` (leafk), `i(x0.xa.xb.rc)` the `rc` of wrap's
    // `xa.xb` (cellb), and `i(x0.xa.xb.xk.rc)` nothing
    let case = "hier_dotted_collision_below";
    let lis = std::fs::read_to_string(repo(&format!("golden/cases/{case}/hspice.lis"))).unwrap();
    assert!(lis.contains("Could not find branch element .rc"));
    let printed: Vec<&str> = lis
        .lines()
        .skip_while(|l| !l.contains("dc transfer curves"))
        .take(6)
        .collect();
    assert!(
        printed.iter().any(|l| l.contains("117.6471m  250.0000m")),
        "{printed:#?}"
    );
    let net = load(repo(&format!("golden/cases/{case}/deck.sp")));
    let rk = info(&net, "x0.xa.xb.xk.rk");
    assert_eq!((rk.def.as_str(), r_value(&rk)), ("leafk", Some(5.0)));
    assert!(
        rk.caveats.iter().any(|c| c.contains("`x0.xa.xb`")),
        "{:?}",
        rk.caveats
    );
    let xk = info(&net, "x0.xa.xb.xk");
    assert_eq!(
        (xk.def.as_str(), xk.binds_to.as_deref()),
        ("cella", Some("leafk"))
    );
    let rc = info(&net, "x0.xa.xb.rc");
    assert_eq!((rc.def.as_str(), r_value(&rc)), ("cellb", Some(3.0)));
    assert!(matches!(
        net.element_info("x0.xa.xb.xk.rc"),
        Err(QueryError::NotFound { .. })
    ));
    assert!(problems(&net).is_empty(), "{:#?}", problems(&net));
    // a device that only the later instance holds has no path
    let (_deck, net) = load_text(
        "dotted_hidden",
        "* t\n.subckt cella a b\nrc a b 2\n.ends\n.subckt cellb a b\nrd a b 3\n.ends\n\
         .subckt mid a b\nxb a b cella\n.ends\n.subckt wrap a b\nxa.xb a b cellb\n.ends\n\
         x0 1 0 wrap\nx0.xa 1 0 mid\n",
    );
    match net.element_info("x0.xa.xb.rc") {
        Err(QueryError::BadArgument(msg)) => {
            assert!(msg.contains("hier_dotted_collision_hidden"), "{msg}")
        }
        other => panic!("{other:?}"),
    }
    assert_eq!(info(&net, "x0.xa.xb.rd").def, "cellb");
}

/// The `.print dc` columns of the listing of `case`: (header, value), in
/// order, over every printed block.
fn printed(case: &str) -> Vec<(String, String)> {
    let lis = std::fs::read_to_string(repo(&format!("golden/cases/{case}/hspice.lis"))).unwrap();
    let lines: Vec<&str> = lis.lines().collect();
    let mut out = Vec::new();
    for (k, l) in lines.iter().enumerate() {
        if l.trim_start().starts_with("volt ") && k + 2 < lines.len() {
            let heads = lines[k + 1].split_whitespace();
            let values = lines[k + 2].split_whitespace().skip(1);
            out.extend(heads.zip(values).map(|(h, v)| (h.to_owned(), v.to_owned())));
        }
    }
    out
}

/// The printed value of the column `header` of `case`.
fn printed_value(case: &str, header: &str) -> String {
    let p = printed(case);
    p.iter()
        .find(|(h, _)| h == header)
        .map(|(_, v)| v.clone())
        .unwrap_or_else(|| panic!("{case}: no printed column {header}: {p:?}"))
}

#[test]
fn golden_elem_dotted_name_collision() {
    // two resistors have the full path `x0.ra.rb`: the device `rb` of the
    // instance `x0.ra` (cell) and the device `ra.rb` of `x0` (wrap). In
    // both line orders, `.print i(x0.ra.rb)` gives 333.3333m, the current
    // of cell's `rb` (2 ohm, with rt1 = 1 ohm): HSPICE splits the path at
    // its last `.`, takes the first circuit with the full name `x0.ra`,
    // then its `rb`
    for case in [
        "elem_dotted_name_collision",
        "elem_dotted_name_collision_rev",
    ] {
        assert_eq!(printed_value(case, "x0.ra.rb"), "333.3333m", "{case}");
        let want = expected(case);
        let shared = want["extra"]["shared_path_resistors"].as_array().unwrap();
        assert_eq!(shared.len(), 2, "{case}");
        let rb = shared.iter().find(|r| r["element"] == "rb").unwrap();
        assert_eq!(rb["definition"], "cell", "{case}");
        let net = load(repo(&format!("golden/cases/{case}/deck.sp")));
        assert!(problems(&net).is_empty(), "{case}: {:#?}", problems(&net));
        let e = info(&net, "x0.ra.rb");
        assert_eq!(
            (e.def.as_str(), e.kind.as_str()),
            ("cell", "resistor"),
            "{case}"
        );
        assert_eq!(r_value(&e), rb["value"].as_f64(), "{case}");
        // the caveat names the rule and the other element
        assert!(
            e.caveats
                .iter()
                .any(|c| c.contains("last `.`") && c.contains("elem_dotted_name_collision")),
            "{case}: {:?}",
            e.caveats
        );
        let r = net.resolve_element("x0.ra.rb").unwrap();
        let v = r.params.iter().find(|p| p.name.eq_ignore_ascii_case("r"));
        assert_eq!(v.and_then(|p| p.value), Some(2.0), "{case}: {r:?}");
        // the instance `x0.ra` is cell's
        assert_eq!(info(&net, "x0.ra").binds_to.as_deref(), Some("cell"));
    }
}

#[test]
fn golden_hier_dotted_collision_hidden() {
    // cellb (wrap's `xa.xb` under `x0`) gets `x0.xa.xb`; cella (mid's `xb`
    // under `x0.xa`) is the later instance with that name and the only one
    // with an `rz`: HSPICE does not find `x0.xa.xb.rz`
    let case = "hier_dotted_collision_hidden";
    let lis = std::fs::read_to_string(repo(&format!("golden/cases/{case}/hspice.lis"))).unwrap();
    assert!(lis.contains("Could not find branch element x0.xa.xb.rz"));
    assert_eq!(printed_value(case, "x0.xa.xb.rc"), "250.0000m");
    let net = load(repo(&format!("golden/cases/{case}/deck.sp")));
    assert!(problems(&net).is_empty(), "{:#?}", problems(&net));
    match net.element_info("x0.xa.xb.rz") {
        Err(QueryError::BadArgument(msg)) => {
            assert!(msg.contains("hier_dotted_collision_hidden"), "{msg}");
            assert!(msg.contains("cella") && msg.contains("cellb"), "{msg}");
        }
        other => panic!("{other:?}"),
    }
    let rc = info(&net, "x0.xa.xb.rc");
    assert_eq!((rc.def.as_str(), r_value(&rc)), ("cellb", Some(3.0)));
}

#[test]
fn golden_hier_dotted_collision_shift() {
    // the later `x0.xa.xb` (cella, circuit 5) is not the last circuit: the
    // directory shifts the names of circuits 5 to 7, but `.print` finds
    // the elements by their own paths
    let case = "hier_dotted_collision_shift";
    let lis = std::fs::read_to_string(repo(&format!("golden/cases/{case}/hspice.lis"))).unwrap();
    assert!(lis.contains("        5 x9.xp.                          cella"));
    assert!(lis.contains("        7 .                               leafk"));
    // `i(x0.xa.xb.xk.rk)` (header `.rk`) is leafk's `rk` (7:rk in the
    // `.op` listing), `i(x9.xp.rp)` (header `x0.xa.xb.xk.rp`) leafp's `rp`
    // (6:rp)
    assert_eq!(printed_value(case, ".rk"), "117.6471m");
    assert_eq!(printed_value(case, "x0.xa.xb.xk.rp"), "115.7895m");
    assert_eq!(printed_value(case, "x0.xa.xb.rc"), "250.0000m");
    let want = expected(case);
    assert_eq!(want["extra"]["collided_circuits"], serde_json::json!([5]));
    let net = load(repo(&format!("golden/cases/{case}/deck.sp")));
    assert!(problems(&net).is_empty(), "{:#?}", problems(&net));
    for (path, def, value) in [
        ("x0.xa.xb.xk.rk", "leafk", 5.0),
        ("x9.xp.rp", "leafp", 7.0),
        ("x0.xa.xb.rc", "cellb", 3.0),
        ("x9.ro", "other", 11.0),
    ] {
        let e = info(&net, path);
        assert_eq!((e.def.as_str(), r_value(&e)), (def, Some(value)), "{path}");
        let listed = want["resistors"]
            .as_array()
            .unwrap()
            .iter()
            .find(|r| r["path"] == path)
            .unwrap_or_else(|| panic!("{path} not in expected.json"));
        assert_eq!(listed["value"].as_f64(), Some(value), "{path}");
    }
    // the shifted directory files cella's `rc` under `x9.xp`, which has no
    // `rc`
    assert!(matches!(
        net.element_info("x9.xp.rc"),
        Err(QueryError::NotFound { .. })
    ));
}

#[test]
fn shared_name_counts_skipped_instances() {
    // `x0.xa` (mid) at the top level, and wrap's `xa` (mid) under `x0`:
    // the walk keeps one of these two instances, which have one definition
    // and one context, but both have a `xb` below them, so `x0.xa.xb` is
    // shared by 2 instances too
    let (_deck, net) = load_text(
        "shared_skipped",
        "* t\n.subckt cell a\nrc a 0 1\n.ends\n.subckt mid a\nxb a cell\n.ends\n\
         .subckt wrap a\nxa a mid\n.ends\nx0.xa 1 mid\nx0 1 wrap\n",
    );
    let e = info(&net, "x0.xa.xb.rc");
    let shared: Vec<&String> = e
        .caveats
        .iter()
        .filter(|c| c.contains("instances have the full name"))
        .collect();
    assert_eq!(shared.len(), 1, "{:?}", e.caveats);
    assert!(
        shared[0].contains("2 instances have the full name `x0.xa`")
            && shared[0].contains("1 more full name"),
        "{}",
        shared[0]
    );
    let xb = info(&net, "x0.xa.xb");
    assert!(
        xb.caveats
            .iter()
            .any(|c| c.contains("2 instances have the full name `x0.xa`")),
        "{:?}",
        xb.caveats
    );
}

#[test]
fn path_caveats_are_capped() {
    // every `X` line of a 30-level path has `m=0`: one caveat, with a
    // count (a line with one node too many makes no instance, so it ends
    // the path: golden_port_count_mismatch)
    let n = 30;
    let mut text = String::from("* t\n");
    for i in 0..n {
        text.push_str(&format!(".subckt c{i} a\nx1 a c{} m=0\n.ends\n", i + 1));
    }
    text.push_str(&format!(".subckt c{n} a\nr1 a 0 1\n.ends\nx0 1 c0 m=0\n"));
    let (_deck, net) = load_text("capped_caveats", &text);
    let path = format!("x0{}.r1", ".x1".repeat(n));
    for caveats in [
        info(&net, &path).caveats,
        net.resolve_element(&path).unwrap().caveats,
    ] {
        let of: Vec<&String> = caveats
            .iter()
            .filter(|c| c.contains("m_not_positive"))
            .collect();
        assert_eq!(of.len(), 1, "{caveats:#?}");
        assert!(of[0].contains(&format!("{} more", n)), "{}", of[0]);
        assert!(caveats.len() < 10, "{caveats:#?}");
    }
}
