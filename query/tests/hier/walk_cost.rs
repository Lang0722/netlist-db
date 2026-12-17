//! The cost of the instance-path search: paths with many readings (instance
//! names with a `.`) answer or are refused past 65536 instances, deep scoped
//! chains answer to 256 levels, and large top levels answer in time linear
//! in the path.

use crate::common::load_text;
use crate::{info, problems};
use netlist_query::QueryError;

#[test]
fn walk_contexts_are_pairs() {
    // the reviewer chains: `s_i` nests and calls `z`, and calls `s_{i+1}`
    // with `xa` and `s_{i+2}` with `xa.xa`; `p_i` calls `d_{i+1}` with
    // `xa`, `p_{i+1}` with `xa.xb` and `q` with `xq`, and `d_i` nests a `q`
    // and calls `p_i`. The paths have many readings: the search makes each
    // instance whose full name starts the path, and refuses a path past
    // 65536 of them, with the reason
    let expo = |n: usize| {
        let mut t = String::from("* t\n");
        for i in 0..n + 3 {
            t.push_str(&format!(
                ".subckt s{i} p\n.subckt z p\nrz p 0 {}\n.ends\nxz p z\n",
                i + 1
            ));
            if i < n + 2 {
                t.push_str(&format!("xa p s{}\n", i + 1));
            }
            if i < n + 1 {
                t.push_str(&format!("xa.xa p s{}\n", i + 2));
            }
            t.push_str("r1 p 0 1\n.ends\n");
        }
        t + "x0 1 s0\n"
    };
    let pairs = |n: usize| {
        let mut t = String::from("* t\n.subckt q n\nrq n 0 1\n.ends\n");
        for i in 1..n + 2 {
            t.push_str(&format!(".subckt p{i} n\n"));
            if i <= n {
                t.push_str(&format!("xa n d{}\nxa.xb n p{}\n", i + 1, i + 1));
            }
            t.push_str(&format!(
                "xq n q\nr1 n 0 1\n.ends\n.subckt d{i} n\n.subckt q n\nrq n 0 2\n.ends\nrq n 0 1\nxb n p{i}\n.ends\n"
            ));
        }
        t + "xa 1 d1\nxa.xb 1 p1\n"
    };
    let mut answered = 0;
    for n in 12..=18 {
        for (kind, text, path, def) in [
            (
                "expo",
                expo(n),
                format!("x0.{}r1", "xa.".repeat(n)),
                format!("s{n}"),
            ),
            (
                "pairs",
                pairs(n),
                // each `xa.xb` reaches the next `p`: `p{n}`
                format!("{}.r1", vec!["xa.xb"; n].join(".")),
                format!("p{n}"),
            ),
        ] {
            let (_deck, net) = load_text(&format!("walk_{kind}{n}"), &text);
            let t = std::time::Instant::now();
            match net.element_info(&path) {
                Ok(e) => {
                    assert_eq!(e.def, def, "{kind}{n}");
                    assert_eq!(e.path, path, "{kind}{n}");
                    answered += 1;
                }
                // `pairs` makes 2^(n+1) instances: refused from n = 15
                Err(QueryError::BadArgument(msg)) => {
                    assert!(kind == "pairs" && n >= 15, "{kind}{n}: {msg}");
                    assert!(msg.contains("too many readings"), "{msg}");
                }
                Err(other) => panic!("{kind}{n}: {other:?}"),
            }
            assert!(
                t.elapsed().as_millis() < 2000,
                "{kind}{n}: {:?}",
                t.elapsed()
            );
        }
    }
    // every expo deck and the pairs decks to 14
    assert_eq!(answered, 10);
}

#[test]
fn walk_is_linear_on_a_deep_scoped_chain() {
    // each `s_i` nests `q` and calls it, then calls `s_{i+1}`: each level
    // is a lookup scope, so the context of each instance on the path is
    // one more than its parent's. The search follows a path to 256 levels
    // of instances (hierarchy_too_deep) and answers deeper paths with the
    // reason, in time linear in the depth
    let chain = |n: usize| {
        let mut t = String::from("* t\n");
        for i in 0..n {
            t.push_str(&format!(
                ".subckt s{i} a\n.subckt q a\nrq a 0 1\n.ends\nxq a q\nx1 a s{}\n.ends\n",
                i + 1
            ));
        }
        t + &format!(".subckt s{n} a\nr1 a 0 1\n.ends\nx0 1 s0\n")
    };
    let n = 12_000;
    let (_deck, net) = load_text("walk_deep_chain", &chain(n));
    let path = format!("x0{}.r1", ".x1".repeat(n));
    let t = std::time::Instant::now();
    match net.element_info(&path) {
        Err(QueryError::BadArgument(msg)) => assert!(msg.contains("below 256 levels"), "{msg}"),
        other => panic!("{other:?}"),
    }
    // the `q` of the deepest level followed: `x0` and 254 `x1`
    let q = info(&net, &format!("x0{}.xq.rq", ".x1".repeat(254)));
    assert_eq!(q.def, "s254>q");
    let dt = t.elapsed();
    assert!(dt.as_millis() < 2000, "{dt:?}");
}

#[test]
fn element_lookup_uses_a_name_index() {
    // a top level with 100k elements: each query looks up the names of
    // the path, not every element
    let n = 100_000;
    let mut text = String::from("* t\n.subckt cell a\nrc a 0 1\n.ends\n");
    for k in 0..n {
        text.push_str(&format!("r{k} a{k} 0 1\n"));
    }
    text.push_str("x1 1 cell\n");
    let (_deck, net) = load_text("name_index", &text);
    // the first query builds the index of the top level
    assert_eq!(info(&net, "x1.rc").def, "cell");
    let t = std::time::Instant::now();
    for k in 0..2000 {
        assert_eq!(info(&net, &format!("r{}", k * 37 % n)).kind, "resistor");
        assert_eq!(info(&net, "x1.rc").def, "cell");
    }
    // a scan of the 100k elements for each of the 4000 queries takes
    // seconds even in release
    assert!(t.elapsed().as_millis() < 1500, "{:?}", t.elapsed());
}

/// A chain of lookup scopes: `s0` .. `s{n+2}` each nest a `z`
/// that they do not call (so each is a lookup scope, as the unused `u`
/// calls `z`) and call the next two with `xa` and `xa.xa`.
fn scoped_chain(n: usize) -> String {
    let mut text = String::from("* t\n.subckt z p\nrz p 0 1\n.ends\n.subckt u p\nxq p z\n.ends\n");
    for i in 0..=n + 2 {
        text.push_str(&format!(".subckt s{i} p\n.subckt z p\nrz p 0 2\n.ends\n"));
        if i < n + 2 {
            text.push_str(&format!("xa p s{}\n", i + 1));
        }
        if i + 2 <= n + 2 {
            text.push_str(&format!("xa.xa p s{}\n", i + 2));
        }
        text.push_str("r1 p 0 1\n.ends\n");
    }
    text + "x0 1 s0\nxu 1 u\n"
}

/// Pairs of lookup scopes: `p{i}` calls `d{i+1}` with `xa` and
/// `p{i+1}` with `xa.xb`; `d{i}` nests a `q` (a lookup scope, as the unused
/// `spare` calls `q`) and calls `p{i}` with `xb`.
fn scoped_pairs(n: usize) -> String {
    let mut text =
        String::from("* t\n.subckt q n\nrq n 0 1\n.ends\n.subckt spare n\nxs n q\n.ends\n");
    for i in 1..=n + 1 {
        text.push_str(&format!(".subckt p{i} n\n"));
        if i <= n {
            text.push_str(&format!("xa n d{}\nxa.xb n p{}\n", i + 1, i + 1));
        }
        text.push_str(&format!(
            "r1 n 0 1\n.ends\n.subckt d{i} n\n.subckt q n\nrq n 0 2\n.ends\nrq n 0 1\nxb n p{i}\n.ends\n"
        ));
    }
    text + "xa 1 d1\nxa.xb 1 p1\n"
}

#[test]
fn walk_is_bounded() {
    // instance names with a `.` give a path many readings. The search makes
    // each instance whose full name starts the path, in creation order, and
    // refuses a path past 65536 of them, with the reason. `x0` and 14 `xa`:
    // about 1600 instances
    let n = 14;
    let (_deck, net) = load_text("walk_scoped_chain", &scoped_chain(n));
    assert!(problems(&net).is_empty(), "{:#?}", problems(&net));
    let typo = format!("x0.{}nosuch", "xa.".repeat(n));
    let t = std::time::Instant::now();
    let got = net.element_info(&typo);
    let dt = t.elapsed();
    assert!(matches!(got, Err(QueryError::NotFound { .. })), "{got:?}");
    assert!(dt.as_millis() < 50, "{dt:?}");
    let r1 = info(&net, &format!("x0.{}r1", "xa.".repeat(n)));
    assert_eq!(r1.def, format!("s{n}"));

    // Fibonacci(60) readings: refused
    let n = 60;
    let (_deck, net) = load_text("walk_scoped_chain60", &scoped_chain(n));
    let typo = format!("x0.{}nosuch", "xa.".repeat(n));
    let t = std::time::Instant::now();
    match net.element_info(&typo) {
        Err(QueryError::BadArgument(msg)) => assert!(msg.contains("too many readings"), "{msg}"),
        other => panic!("{other:?}"),
    }
    assert!(t.elapsed().as_millis() < 2000, "{:?}", t.elapsed());

    // 2^(n+1) instances
    let n = 9;
    let (_deck, net) = load_text("walk_scoped_pairs", &scoped_pairs(n));
    assert!(problems(&net).is_empty(), "{:#?}", problems(&net));
    let typo = format!("{}.zz", vec!["xa.xb"; n].join("."));
    let t = std::time::Instant::now();
    let got = net.element_info(&typo);
    let dt = t.elapsed();
    assert!(matches!(got, Err(QueryError::NotFound { .. })), "{got:?}");
    assert!(dt.as_millis() < 50, "{dt:?}");
    let r1 = info(&net, &format!("{}.r1", vec!["xa.xb"; n].join(".")));
    assert_eq!(r1.def, format!("p{n}"));

    // each level has `xa` and `xa.xa`, both calling `s`: HSPICE rejects the
    // deck (a call cycle), and a path stops at the first line that calls
    // `s` inside an instance of it, with the reason
    let (_deck, net) = load_text(
        "dotted_states",
        "* t\n.subckt s p\nxa p s\nxa.xa p s\nr1 p 0 1\n.ends\nxa 1 s\nxa.xa 1 s\n",
    );
    assert_eq!(info(&net, "xa.r1").def, "s");
    for path in [
        format!("{}.zz", ["xa"; 60].join(".")),
        format!("{}.r1", ["xa"; 2000].join(".")),
    ] {
        let t = std::time::Instant::now();
        match net.element_info(&path) {
            Err(QueryError::BadArgument(msg)) => {
                assert!(msg.contains("inside an instance of it"), "{msg}")
            }
            other => panic!("{other:?}"),
        }
        assert!(t.elapsed().as_millis() < 50, "{:?}", t.elapsed());
    }
    // a dead end at every level (`xa.xa` calls an undefined name)
    let (_deck, net) = load_text(
        "dotted_dead_ends",
        "* t\n.subckt s p\nxa p s\nxa.xa p dead\nr1 p 0 1\n.ends\nxa 1 s\n",
    );
    let path = format!("{}.r1", ["xa"; 20_000].join("."));
    let t = std::time::Instant::now();
    assert!(net.element_info(&path).is_err());
    assert!(t.elapsed().as_secs() < 5, "{:?}", t.elapsed());
}
