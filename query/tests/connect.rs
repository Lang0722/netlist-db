//! `.connect`: the statements in `subckt_info` and `summary`, and the nets
//! that they join in `net_info`, `trace_net` and `element_info`. HSPICE ran
//! the decks of `scripts/hspice_kit/connect` that the tests name (see
//! `golden/NOTES.md`, "Nodes and nets"); the rest are the choices of
//! "Choices not probed", `.connect`.

use netlist_query::{
    ConnectStmt, Level, NetInfo, NetTrace, NetView, Netlist, QueryError, TraceDir,
};

mod common;
use common::{all_page, load_text, owned, pins, repo, with_code};

/// (node1, node2, line, alter, in_if) of `c`.
fn stmts(c: &[ConnectStmt]) -> Vec<(&str, &str, u32, Option<u32>, bool)> {
    c.iter()
        .map(|c| {
            (
                c.node1.as_str(),
                c.node2.as_str(),
                c.loc.line,
                c.alter,
                c.in_if,
            )
        })
        .collect()
}

fn json(v: &impl serde::Serialize) -> serde_json::Value {
    serde_json::to_value(v).unwrap()
}

#[test]
fn statements_listed() {
    let (_deck, net) = load_text(
        "listed",
        "* t\n.subckt s p q\n.connect p n\n.if (1)\n.connect n m\n.endif\nR1 m q 1\n.ends\n\
         .subckt plain z\nR1 z 0 1\n.ends\n.connect A b\nX1 a b s\nX2 c plain\n.alter\n.connect a c\n",
    );
    let s = net.subckt_info("s", &all_page()).unwrap();
    assert_eq!(
        stmts(&s.connects),
        [("p", "n", 3, None, false), ("n", "m", 5, None, true)]
    );
    assert_eq!(s.connects_total, 2);
    let sum = net.summary();
    assert_eq!(
        stmts(&sum.top_level_connects),
        [("A", "b", 12, None, false), ("A", "c", 16, Some(1), false)]
    );
    assert_eq!(sum.top_level_connects_total, 2);
    // the fields are in the JSON only when there are statements
    let plain = json(&net.subckt_info("plain", &all_page()).unwrap());
    assert!(plain.get("connects").is_none() && plain.get("connects_total").is_none());
    let s = json(&s);
    assert_eq!(s["connects_total"], 2);
    assert_eq!(s["connects"][1]["in_if"], true);
    assert_eq!(s["connects"][0]["alter"], serde_json::Value::Null);
}

#[test]
fn statements_capped() {
    // at most 500 in the list, with the total
    let mut text = String::from("* t\nR1 n0 0 1\n");
    for k in 0..600 {
        text.push_str(&format!(".connect n0 m{k}\n"));
    }
    let (_deck, net) = load_text("capped", &text);
    let sum = net.summary();
    assert_eq!(sum.top_level_connects.len(), 500);
    assert_eq!(sum.top_level_connects_total, 600);
    let (_none, none) = load_text("none", "* t\nR1 a 0 1\n");
    let none = json(&none.summary());
    assert!(none.get("top_level_connects").is_none());
    assert!(none.get("top_level_connects_total").is_none());
}

fn info(net: &Netlist, scope: &str, name: &str) -> NetInfo {
    net.net_info(scope, name, NetView::Logical, &all_page())
        .unwrap_or_else(|e| panic!("net_info({scope:?}, {name:?}): {e}"))
}

/// The caveats that mention `.connect`, with the directories of the
/// places taken out (`main.sp:2`).
fn connect_caveats(caveats: &[String]) -> Vec<String> {
    caveats
        .iter()
        .filter(|c| c.contains(".connect"))
        .map(|c| no_dirs(c))
        .collect()
}

/// `text` with the directory of each `main.sp` path taken out.
fn no_dirs(text: &str) -> String {
    text.split(' ')
        .map(|word| match (word.find('/'), word.rfind("/main.sp")) {
            (Some(a), Some(b)) => format!("{}{}", &word[..a], &word[b + 1..]),
            _ => word.to_owned(),
        })
        .collect::<Vec<_>>()
        .join(" ")
}

/// The (from_net, to_scope, to_net, direction) of each hop of a trace.
fn hops(t: &NetTrace) -> Vec<(String, String, String, String)> {
    t.hops
        .items
        .iter()
        .map(|h| {
            (
                h.from_net.clone(),
                h.to_scope.clone(),
                h.to_net.clone(),
                h.direction.clone(),
            )
        })
        .collect()
}

#[test]
fn joined_nodes_are_one_net() {
    // `.connect a b`: one net, named `a`; asking for `b` answers for `a`
    let (_deck, net) = load_text("basic", "* t\n.connect a b\nR1 a 0 1\nR2 b 0 1\nR3 c 0 1\n");
    let a = info(&net, "", "a");
    assert_eq!(pins(&a), owned(&[("r1", "1"), ("r2", "1")]));
    assert_eq!((a.net.as_str(), a.total), ("a", 2));
    assert_eq!(
        connect_caveats(&a.caveats),
        [
            "net `a` joins 2 nodes by `.connect` (main.sp:2): `a`, `b`. HSPICE evaluates them as one node (HSPICE keeps the first node of the first `.connect` statement of the net, measured: decks of `scripts/hspice_kit/connect`), so the pins of all of them are listed"
        ]
    );
    let b = info(&net, "", "b");
    assert_eq!(pins(&b), pins(&a));
    assert_eq!(b.net, "a");
    assert_eq!(
        connect_caveats(&b.caveats)[0],
        "`b` is joined to `a` by `.connect` (main.sp:2): HSPICE evaluates the joined nodes as one node, `a` (HSPICE keeps the first node of the first `.connect` statement of the net, measured: decks of `scripts/hspice_kit/connect`). This answer is for that net"
    );
    assert_eq!(connect_caveats(&b.caveats).len(), 2);
    // a net that no statement joins has no such caveat
    let c = info(&net, "", "c");
    assert!(connect_caveats(&c.caveats).is_empty(), "{:?}", c.caveats);
    assert_eq!(pins(&c), owned(&[("r3", "1")]));
}

#[test]
fn kept_node_by_statement_order() {
    // the nodes that statements join make groups, and a group keeps the
    // name of its oldest part (decks of `scripts/hspice_kit/connect`)
    let deck = |name: &str, stmts: &str| {
        load_text(name, &format!("* t\n{stmts}R1 a 0 1\nR2 b 0 1\nR3 c 0 1\n"))
    };
    for (name, stmts, kept) in [
        ("chain", ".connect a b\n.connect b c\n", "a"),
        ("chain_rev", ".connect b c\n.connect a b\n", "b"),
        ("second_kept", ".connect a b\n.connect c b\n", "a"),
        ("first_replaced", ".connect a b\n.connect c a\n", "a"),
        (
            "repeated",
            ".connect a b\n.connect a b\n.connect b c\n",
            "a",
        ),
    ] {
        let (_deck, net) = deck(name, stmts);
        for asked in ["a", "b", "c"] {
            let i = info(&net, "", asked);
            assert_eq!(i.net, kept, "{name}: {asked}");
            assert_eq!(i.total, 3, "{name}: {asked}");
        }
    }
    // a repeated statement is listed with the others
    let (_deck, net) = deck("repeated_places", ".connect a b\n.connect a b\n");
    let a = info(&net, "", "a");
    assert!(
        connect_caveats(&a.caveats)[0]
            .starts_with("net `a` joins 2 nodes by `.connect` (main.sp:2, main.sp:3): `a`, `b`."),
        "{:?}",
        a.caveats
    );
    // `.connect a a` and `.connect A a` join nothing (a warning)
    let (_deck, net) = deck("self", ".connect a a\n.connect A a\n");
    let a = info(&net, "", "a");
    assert_eq!(a.total, 1);
    assert!(connect_caveats(&a.caveats).is_empty(), "{:?}", a.caveats);
    assert_eq!(with_code(&net, "connect_same_node").len(), 2);
}

#[test]
fn ground_and_global_keep_their_names() {
    // a name of ground makes the joined net ground, on either side; but
    // HSPICE rejects the deck when ground is not the first node of the
    // first statement of the net (decks `connect_ground_first`,
    // `connect_ground_second`)
    for (name, stmt, rejected) in [
        ("ground_first", ".connect 0 n\n", false),
        ("ground_second", ".connect n gnd\n", true),
    ] {
        let (_deck, net) = load_text(name, &format!("* t\n{stmt}R1 n x 1\nR2 x 0 1\n"));
        let n = info(&net, "", "n");
        assert!(n.is_ground, "{name}");
        assert_eq!(n.net, "0", "{name}");
        assert_eq!(pins(&n), owned(&[("r1", "1"), ("r2", "2")]), "{name}");
        let c = connect_caveats(&n.caveats);
        assert!(
            c[0].starts_with("`n` is joined to ground by `.connect`"),
            "{c:?}"
        );
        assert!(
            c[1].contains(
                "A name of ground makes the joined net ground (deck `connect_ground_first`)"
            ),
            "{c:?}"
        );
        assert_eq!(c[1].contains("HSPICE replaces ground"), rejected, "{c:?}");
        let errors = with_code(&net, "connect_ground");
        assert_eq!(errors.len(), usize::from(rejected), "{name}");
        if rejected {
            assert_eq!(errors[0].level, Level::Error);
            assert_eq!(
                errors[0].message,
                "`.connect n gnd` at the top level joins ground to a net that keeps the name `n`: HSPICE replaces ground by that node (\"Node 0 is replaced by node n\") and rejects the deck (\"No connections on ground node\", decks `connect_ground_second`, `connect3_ground_joins_group` of `scripts/hspice_kit/connect`). Ground is kept only as the first node of the first statement of its net. Answers read the net as ground"
            );
            assert!(
                net.summary().expanded_note.is_some_and(|n| n.contains(
                    "caveat: 1 `.connect` statement on instance paths replaces ground by another node, and HSPICE rejects the deck (diagnostic `connect_ground`)"
                )),
                "{name}"
            );
        }
        // asked by a name of ground: shown as asked
        assert_eq!(info(&net, "", "GND").net, "GND");
    }
    // a `.global` name kept: the joined net is that `.global` net, so a
    // trace stops there (deck `connect3_global_first`)
    let (_deck, net) = load_text(
        "global",
        "* t\n.global vdd\n.subckt s p\n.connect vdd n\nR1 n p 1\nR9 vdd 0 1\n.ends\nX1 a s\nV1 vdd 0 1\n",
    );
    let n = info(&net, "x1", "n");
    assert!(n.is_global);
    assert_eq!(n.net, "vdd");
    assert_eq!(pins(&n), owned(&[("r1", "1"), ("r9", "1")]));
    let t = net
        .trace_net("x1", "n", TraceDir::Both, 5, &all_page())
        .unwrap();
    assert!(t.hops.items.is_empty());
    assert_eq!(t.net, "vdd");
    // a local name kept: in the subckt, the `.global` name that it
    // replaces is that local net, and the `.global` net of the top level
    // does not change (deck `connect2_global_used`)
    let (_deck, net) = load_text(
        "global_replaced",
        "* t\n.global vdd\n.subckt s p\n.connect n vdd\nR1 n p 1\nR9 vdd 0 1\n.ends\nX1 a s\nV1 vdd 0 1\n",
    );
    let v = info(&net, "x1", "vdd");
    assert!(!v.is_global);
    assert_eq!(v.net, "n");
    assert_eq!(pins(&v), owned(&[("r1", "1"), ("r9", "1")]));
    assert!(
        connect_caveats(&v.caveats)[1].ends_with(
            ". The `.global` name `vdd` is this net in `s` only: the `.global` net of the other levels does not change (decks `connect2_global_used`, `connect2_two_globals_used`)"
        ),
        "{:?}",
        v.caveats
    );
    let top = info(&net, "", "vdd");
    assert!(top.is_global);
    assert_eq!(pins(&top), owned(&[("v1", "1")]));
    // two `.global` names: one net in the subckt only (deck
    // `connect2_two_globals_used`)
    let (_deck, net) = load_text(
        "two_globals",
        "* t\n.global vdd vss\n.subckt s p\n.connect vdd vss\nR1 vdd p 1\nR2 vss p 1\n.ends\n\
         X1 a s\nV1 vdd 0 1\nR3 vss 0 1\n",
    );
    let v = info(&net, "x1", "vss");
    assert_eq!(v.net, "vdd");
    assert!(v.is_global);
    assert_eq!(pins(&v), owned(&[("r1", "1"), ("r2", "1")]));
    assert_eq!(pins(&info(&net, "", "vss")), owned(&[("r3", "1")]));
}

#[test]
fn port_joined_to_internal_node() {
    // `.connect n p` in a subckt: `n` is kept, and it is the port's net,
    // so a trace goes up and down through the port
    let (_deck, net) = load_text(
        "port",
        "* t\n.subckt s p q\n.connect n p\nR1 n q 1\n.ends\nX1 a b s\nR9 a 0 1\n",
    );
    let n = info(&net, "x1", "n");
    assert!(n.is_port);
    assert_eq!(n.net, "n");
    assert_eq!(pins(&n), owned(&[("r1", "1")]));
    let p = info(&net, "x1", "p");
    assert_eq!(p.net, "n");
    assert!(p.is_port);
    let up = net
        .trace_net("x1", "n", TraceDir::Up, 5, &all_page())
        .unwrap();
    assert_eq!(
        hops(&up),
        [("n".into(), "".into(), "a".into(), "up".into())]
    );
    assert!(
        up.caveats.iter().any(|c| c.starts_with(
            "`n` in `x1` joins the nodes n, p by `.connect`: HSPICE evaluates them as one node"
        )),
        "{:?}",
        up.caveats
    );
    let down = net
        .trace_net("", "a", TraceDir::Down, 5, &all_page())
        .unwrap();
    assert_eq!(
        hops(&down),
        [("a".into(), "x1".into(), "n".into(), "down".into())]
    );
    // the trace from the top net notes the joined net it reaches
    assert!(
        down.caveats
            .iter()
            .any(|c| c.contains("joins the nodes n, p")),
        "{:?}",
        down.caveats
    );
}

/// The note of a trace lists the first 20 nodes of a joined net, as the
/// other caveats of `.connect` do.
#[test]
fn trace_note_caps_the_nodes() {
    let mut text = String::from("* t\n.subckt s p\n");
    for k in 0..25 {
        text.push_str(&format!(".connect p n{k}\nR{k} n{k} 0 1\n"));
    }
    text.push_str(".ends\nX1 a s\nR99 a 0 1\n");
    let (_deck, net) = load_text("trace_cap", &text);
    let down = net
        .trace_net("", "a", TraceDir::Down, 5, &all_page())
        .unwrap();
    let note = down
        .caveats
        .iter()
        .find(|c| c.contains("by `.connect`"))
        .unwrap_or_else(|| panic!("{:?}", down.caveats));
    // 26 nodes: 20 named, then the count of the others
    let list = note
        .split("joins the nodes ")
        .nth(1)
        .and_then(|r| r.split(" by `.connect`").next())
        .unwrap();
    assert_eq!(list.split(", ").count(), 21, "{note}");
    assert!(list.ends_with(", and 6 more"), "{note}");
}

#[test]
fn two_ports_joined() {
    // HSPICE rejects the deck (`connect_two_ports`); the answer still joins
    let (_deck, net) = load_text(
        "two_ports",
        "* t\n.subckt s p q\n.connect p q\nR1 p 0 1\nR2 q 0 1\n.ends\nX1 a b s\n",
    );
    assert_eq!(with_code(&net, "connect_ports").len(), 1);
    let q = info(&net, "x1", "q");
    assert_eq!(q.net, "p");
    assert_eq!(q.total, 2);
    assert!(
        connect_caveats(&q.caveats)[1].contains(
            "It joins 2 ports of `s`, and HSPICE rejects such a definition (diagnostic `connect_ports`)"
        ),
        "{:?}",
        q.caveats
    );
    // up from the joined net: both ports, to both nets of the parent
    let up = net
        .trace_net("x1", "p", TraceDir::Up, 1, &all_page())
        .unwrap();
    assert_eq!(
        hops(&up),
        [
            ("p".into(), "".into(), "a".into(), "up".into()),
            ("p".into(), "".into(), "b".into(), "up".into())
        ]
    );
}

/// The node that the message of a Warning `connect_unused` names.
fn named_node(message: &str) -> &str {
    message
        .split(" names `")
        .nth(1)
        .and_then(|rest| rest.split('`').next())
        .unwrap()
}

#[test]
fn names_that_nothing_uses() {
    // a statement that names a node that no element line and no port of
    // its level uses joins nothing, with a Warning that names the first
    // such node, on either side (decks `connect_unused_node`,
    // `connect2_unused_first`); another statement does not make a name
    // used (`connect3_through_unused`), an `X` line does
    // (`connect3_used_by_x`)
    let (_deck, net) = load_text(
        "unused",
        "* t\n.subckt s p\nR1 p 0 1\n.ends\n.connect a zz\n.connect yy a\n.connect p q\n\
         .connect zz b\n.connect a x\nR1 a 0 1\nR2 b 0 1\nX1 x s\n",
    );
    let unused = with_code(&net, "connect_unused");
    assert_eq!(unused.len(), 4, "{unused:?}");
    assert!(unused.iter().all(|d| d.level == Level::Warning));
    assert_eq!(
        unused[0].message,
        "`.connect a zz` at the top level names `zz`, which no element line and no port of this level uses: HSPICE ignores the statement (\"Node zz defined in .connect is invalid, the .connect ignored\", decks `connect_unused_node`, `connect2_unused_first`, `connect_global` of `scripts/hspice_kit/connect`). Answers join nothing"
    );
    let named: Vec<&str> = unused.iter().map(|d| named_node(&d.message)).collect();
    assert_eq!(named, ["zz", "yy", "p", "zz"]);
    // nothing joined but `a` and the node of the `X` line
    let a = info(&net, "", "a");
    assert_eq!(pins(&a), owned(&[("r1", "1"), ("x1", "p")]));
    let b = info(&net, "", "b");
    assert_eq!(pins(&b), owned(&[("r2", "1")]));
    assert!(connect_caveats(&b.caveats).is_empty(), "{:?}", b.caveats);
    // a name in no element line is not found
    for name in ["zz", "q"] {
        assert!(matches!(
            net.net_info("", name, NetView::Logical, &all_page()),
            Err(QueryError::NotFound { .. })
        ));
    }
    // in a subckt, a `.global` name that no element of the subckt uses
    // (decks `connect_global`, `connect_two_globals`)
    let (_deck, net) = load_text(
        "unused_global",
        "* t\n.global vdd vss\n.subckt s p\n.connect n vdd\n.connect vdd vss\nR1 n p 1\n.ends\n\
         X1 a s\nV1 vdd 0 1\nR2 vss 0 1\n",
    );
    let unused = with_code(&net, "connect_unused");
    let named: Vec<&str> = unused.iter().map(|d| named_node(&d.message)).collect();
    assert_eq!(named, ["vdd", "vdd"]);
    let n = info(&net, "x1", "n");
    assert!(!n.is_global);
    assert_eq!(n.net, "n");
}

#[test]
fn hierarchical_name_read_as_written() {
    // the manual forbids it: a warning, and the name is a node of this
    // level, as written
    let (_deck, net) = load_text(
        "hier_name",
        "* t\n.subckt s p\nR1 p n 1\n.ends\n.connect a x1.n\nX1 a s\nR2 a 0 1\n",
    );
    assert_eq!(with_code(&net, "connect_hier_name").len(), 1);
    // no element line of the top level names `x1.n`: nothing joined (deck
    // `connect_hier_name`), and no other Warning
    assert!(with_code(&net, "connect_unused").is_empty());
    let a = info(&net, "", "a");
    assert_eq!(pins(&a), owned(&[("x1", "p"), ("r2", "1")]));
    assert!(connect_caveats(&a.caveats).is_empty(), "{:?}", a.caveats);
    // the net `n` of `x1` is not joined
    let n = info(&net, "x1", "n");
    assert_eq!(pins(&n), owned(&[("r1", "2")]));
}

#[test]
fn if_branch_and_alter() {
    let (_deck, net) = load_text(
        "if_alter",
        "* t\n.if (1)\n.connect a b\n.endif\nR1 a 0 1\nR2 b 0 1\nR3 c 0 1\n.alter\n.connect a c\n",
    );
    let a = info(&net, "", "a");
    assert_eq!(a.total, 2);
    // the branch is taken: no caveat for it
    let c = connect_caveats(&a.caveats);
    assert_eq!(c.len(), 2, "{c:?}");
    assert_eq!(
        c[1],
        "`.connect a c` of .alter #1 at main.sp:9 joins these nodes in the later runs: this answer describes the first run"
    );
    // the `.alter` statement is not applied: `c` stays its own net
    let cn = info(&net, "", "c");
    assert_eq!((cn.net.as_str(), cn.total), ("c", 1));
    assert_eq!(
        connect_caveats(&cn.caveats),
        [
            "`.connect a c` of .alter #1 at main.sp:9 joins these nodes in the later runs: this answer describes the first run"
        ]
    );
}

#[test]
fn if_branches_that_hspice_takes() {
    // HSPICE applies a statement of the branch that it takes, and none of
    // another branch (decks `connect_if_true`, `connect_if_false`,
    // `connect2_if_false_used`)
    let deck = |name: &str, head: &str| {
        load_text(
            name,
            &format!("* t\n.param p=0\n{head}R1 a 0 1\nR2 b 0 1\nR3 c 0 1\nR4 d 0 1\n"),
        )
    };
    for (name, head, joined) in [
        ("if_true", ".if (p==0)\n.connect a b\n.endif\n", "b"),
        ("if_false", ".if (p>0)\n.connect a b\n.endif\n", ""),
        (
            "if_else",
            ".if (p>0)\n.connect a c\n.else\n.connect a b\n.endif\n",
            "b",
        ),
        (
            "elseif",
            ".if (p>0)\n.connect a c\n.elseif ('p<1')\n.connect a b\n.else\n.connect a d\n.endif\n",
            "b",
        ),
        (
            "nested",
            ".if (1)\n.if (p)\n.connect a c\n.else\n.connect a b\n.endif\n.else\n.connect a d\n.endif\n",
            "b",
        ),
    ] {
        let (_deck, net) = deck(name, head);
        for node in ["b", "c", "d"] {
            let kept = if node == joined { "a" } else { node };
            let i = info(&net, "", node);
            assert_eq!(i.net, kept, "{name}: {node}");
            assert!(
                !i.caveats.iter().any(|c| c.contains("cannot evaluate")),
                "{name}: {:?}",
                i.caveats
            );
        }
        // the statement of a branch that is not taken gets no diagnostic
        assert!(
            common::all_diags(&net)
                .iter()
                .all(|d| !d.code.starts_with("connect")),
            "{name}"
        );
    }
    // in a subckt, a condition that names a parameter depends on the
    // instance: applied, with a caveat; one with no name is evaluated
    let (_deck, net) = load_text(
        "if_subckt",
        "* t\n.subckt s p w=1\n.if (w>0)\n.connect a b\n.endif\n.if (0)\n.connect a c\n.endif\n\
         R1 a p 1\nR2 b 0 1\nR3 c 0 1\n.ends\nX1 x s\n",
    );
    let b = info(&net, "x1", "b");
    assert_eq!(b.net, "a");
    assert!(
        connect_caveats(&b.caveats).iter().any(|c| c.starts_with(
            "the `.connect` line at main.sp:4 is in a branch of an `.if` block whose condition the query layer cannot evaluate here"
        )),
        "{:?}",
        b.caveats
    );
    assert_eq!(info(&net, "x1", "c").net, "c");
}

#[test]
fn element_pins_name_the_joined_net() {
    let (_deck, net) = load_text("element", "* t\n.connect a b\nR1 a b 1\nR2 b 0 1\n");
    let e = net.element_info("r2").unwrap();
    assert_eq!(e.pins[0].net, "b");
    assert_eq!(e.pins[0].joined_net.as_deref(), Some("a"));
    assert_eq!(e.pins[1].joined_net, None);
    assert_eq!(
        no_dirs(e.caveats.last().unwrap()),
        "`.connect` joins nodes of `R2` to other nodes, so HSPICE evaluates them as the nodes it keeps: 1 on `b` is on `a` (HSPICE keeps the first node of the first `.connect` statement of the net, measured: decks of `scripts/hspice_kit/connect`). `net` is the node as written; `joined_net` is the node that HSPICE keeps, and `net_info` gives one net for either name"
    );
    let json = serde_json::to_value(&e).unwrap();
    assert_eq!(json["pins"][0]["joined_net"], "a");
    assert!(json["pins"][1].get("joined_net").is_none());
    // the kept node itself is not moved
    let r1 = net.element_info("r1").unwrap();
    assert_eq!(r1.pins[0].joined_net, None);
    assert_eq!(r1.pins[1].joined_net.as_deref(), Some("a"));
}

#[test]
fn dspf_and_connect_meet() {
    // the DSPF nets are read first; a caveat says that both meet
    let text = std::fs::read_to_string(repo("golden/cases/dspf_included/deck.sp")).unwrap();
    let text = text.replacen(".ENDS", ".connect Y yy\nRL yy VSS 1k\n.ENDS", 1);
    let (_deck, net) = load_text("dspf", &text);
    let y = info(&net, "xi", "y");
    assert!(
        pins(&y).contains(&("rl".to_owned(), "1".to_owned())),
        "{:?}",
        pins(&y)
    );
    assert!(
        y.caveats.iter().any(|c| c
            == "`inv` has a DSPF and `.connect` joins nodes of this net: the answer reads the DSPF nets first and then joins the `.connect` nodes (deck `connect_dspf`)"),
        "{:?}",
        y.caveats
    );
    let yy = info(&net, "xi", "yy");
    assert_eq!(yy.net, "Y");
    assert_eq!(yy.total, y.total);
}

/// A node that `.connect` names and that two blocks hold leads to both:
/// the net is the same whichever of its nodes is asked (a node of the
/// first block, of the second, or of the `.connect` statement).
#[test]
fn shared_connect_node_joins_both_blocks() {
    let dspf = "*|DSPF 1.0\n*|DELIMITER :\n.SUBCKT cell P Q\n*|NET P 1e-15\n*|P (P I 0 0 0)\n*|I (X1:A X1 A I 0 0 0)\nR1 P X1:A 1\n*|NET Q 1e-15\n*|P (Q I 0 0 0)\n*|I (X1:A X1 A I 0 0 0)\nR2 Q X1:A 2\n* Instance Section\n.connect W X1:A\nRW W 0 1\n.ENDS\n";
    let main = "* t\n.include 'cell.dspf'\nxi p q cell\nr1 p 0 1\n.end\n";
    let deck = common::write_deck("shared_node", &[("main.sp", main), ("cell.dspf", dspf)]);
    let net = common::load(&deck.main);
    let mut answers = Vec::new();
    for asked in ["P", "Q", "W", "X1:A"] {
        let n = info(&net, "xi", asked);
        assert!(
            n.caveats
                .iter()
                .any(|c| c
                    .starts_with("`.connect` joins nodes of the DSPF nets `P`, `Q` (1 R, 0 C)")),
            "{asked}: {:?}",
            n.caveats
        );
        let mut got = pins(&n);
        got.sort();
        answers.push((n.net, got, n.parasitics.map(|p| p.r_count)));
    }
    assert!(answers.iter().all(|a| *a == answers[0]), "{answers:?}");
    assert_eq!(answers[0].0, "P");
}

/// In a definition with an included DSPF, `joined_net` is the node that
/// `.connect` keeps, and `net_info` gives one net, named by its block, for
/// the node as written and for that node: what the caveat says.
#[test]
fn joined_net_in_a_dspf_definition() {
    let text = std::fs::read_to_string(repo("golden/cases/dspf_included/deck.sp")).unwrap();
    let text = text.replacen(".ENDS", ".connect MN1:D yy\nRL yy VSS 1k\n.ENDS", 1);
    let (_deck, net) = load_text("dspf_joined_net", &text);
    let e = net.element_info("xi.rl").unwrap();
    assert_eq!(e.pins[0].joined_net.as_deref(), Some("MN1:D"));
    assert!(
        e.caveats.iter().any(|c| c.ends_with(
            "`joined_net` is the node that HSPICE keeps, and `net_info` gives one net for either name"
        )),
        "{:?}",
        e.caveats
    );
    let written = info(&net, "xi", "yy");
    let kept = info(&net, "xi", "MN1:D");
    assert_eq!((written.net.as_str(), kept.net.as_str()), ("Y", "Y"));
    assert_eq!(pins(&written), pins(&kept));
}

#[test]
fn two_dspf_nets_joined_answer_alike() {
    // `.connect A Y` joins the nets of two `*|NET` blocks: every node of
    // either answers for one net, the first block in the file, with the
    // pins of both and a caveat that names the other block
    let text = std::fs::read_to_string(repo("golden/cases/dspf_included/deck.sp")).unwrap();
    let text = text.replacen(".ENDS", ".connect A Y\n.ENDS", 1);
    let (_deck, net) = load_text("two_blocks", &text);
    let both = owned(&[("mn1", "d"), ("mn1", "g"), ("mp1", "d"), ("mp1", "g")]);
    for asked in ["A", "Y", "A:1", "mn1:d", "MP1:G"] {
        let n = info(&net, "xi", asked);
        assert_eq!(n.net, "A", "{asked}");
        let mut got = pins(&n);
        got.sort();
        assert_eq!(got, both, "{asked}");
        assert!(n.is_port, "{asked}");
        assert_eq!(n.parasitics.as_ref().map(|p| p.r_count), Some(3), "{asked}");
        assert!(
            n.caveats.iter().any(|c| c.starts_with(
                "`.connect` joins nodes of the DSPF nets `A`, `Y` (2 R, 1 C) (their `*|NET` blocks in "
            )),
            "{asked}: {:?}",
            n.caveats
        );
    }
    // the physical view of either block name: both blocks too
    for asked in ["A", "Y"] {
        let p = net
            .net_info("xi", asked, NetView::Physical, &all_page())
            .unwrap();
        assert_eq!(p.net, "A", "{asked}");
        // the device pins and the parasitic R and C of both blocks
        assert_eq!(p.total, 17, "{asked}: {:?}", p.connections.items);
    }
}

#[test]
fn two_ports_joined_climb_both() {
    // the walk up to the block of a net above goes through both ports
    // that `.connect` joins: `p1` and `p2` of `x1` are `a` and `b` of the
    // top level, and only `b` has a block
    let deck = common::write_deck(
        "climb_both",
        &[
            (
                "main.sp",
                "* t\n.option sim_dspf=\"top.dspf\"\n.subckt s p1 p2\n.connect p1 p2\nR1 p1 0 1\n.ends\n\
                 X1 a b s\nRa a 0 1\nRb b 0 1\n.end\n",
            ),
            (
                "top.dspf",
                "*|DSPF 1.0\n*|DIVIDER /\n*|DELIMITER :\n*|NET b 1e-15\n*|P (b I 0 0 0)\n\
                 R1 b b:1 5\nC1 b:1 0 1e-15\n",
            ),
        ],
    );
    let net = common::load(&deck.main);
    for asked in ["p1", "p2"] {
        let p = info(&net, "x1", asked)
            .parasitics
            .unwrap_or_else(|| panic!("{asked}"));
        assert_eq!(
            (p.dspf_net.as_deref(), p.dspf_scope.as_deref()),
            (Some("b"), Some(""))
        );
    }
}

#[test]
fn a_block_named_for_a_joined_port() {
    // a `*|NET` block of a back-annotated file names a node that
    // `.connect` joins to a port: it is a net of the scope, as the port
    // is, whichever node is asked
    let deck = common::write_deck(
        "joined_port_block",
        &[
            (
                "main.sp",
                "* t\n.option sim_dspf=\"s s.dspf\"\n.subckt s p\n.connect q p\nRq q 0 1\n.ends\n\
                 X1 a s\nRa a 0 1\n.end\n",
            ),
            (
                "s.dspf",
                "*|DSPF 1.0\n*|DIVIDER /\n*|DELIMITER :\n.SUBCKT s p\n*|NET q 1e-15\n\
                 *|P (q I 0 0 0)\nR1 q q:1 5\nC1 q:1 0 1e-15\n.ENDS\n",
            ),
        ],
    );
    let net = common::load(&deck.main);
    assert!(with_code(&net, "dspf_net_unmatched").is_empty());
    for asked in ["p", "q"] {
        let n = info(&net, "x1", asked);
        assert!(n.is_port, "{asked}");
        assert_eq!(n.parasitics.map(|p| p.r_count), Some(1), "{asked}");
    }
}

#[test]
fn every_answer_gives_the_if_and_alter_caveats() {
    // `element_info` and `trace_net` give the caveats of the `.if` and
    // `.alter` statements of the nets they answer for, as `net_info` does
    let (_deck, net) = load_text(
        "if_alter_all",
        "* t\n.if (nothing>0)\n.connect a b\n.endif\nR1 a 0 1\nR2 b 0 1\nR3 c 0 1\n.alter\n.connect a c\n",
    );
    // a condition with no value: the branch is applied, with a caveat
    let if_text = "the `.connect` line at main.sp:3 is in a branch of an `.if` block whose condition the query layer cannot evaluate here (in a subckt, a condition that names a parameter, which each instance evaluates; or a condition with no value), so the nodes are joined whatever the condition. HSPICE joins nothing in a branch that it does not take (decks `connect_if_false`, `connect2_if_false_used`)";
    let alter_text = "`.connect a c` of .alter #1 at main.sp:9 joins these nodes in the later runs: this answer describes the first run";
    let a = connect_caveats(&info(&net, "", "a").caveats);
    assert!(a.contains(&if_text.to_owned()) && a.contains(&alter_text.to_owned()));
    let r2 = connect_caveats(&net.element_info("r2").unwrap().caveats);
    assert_eq!(r2[1..], [if_text.to_owned(), alter_text.to_owned()]);
    let r3 = connect_caveats(&net.element_info("r3").unwrap().caveats);
    assert_eq!(r3, [alter_text]);
    let t = net
        .trace_net("", "b", TraceDir::Both, 3, &all_page())
        .unwrap();
    let t = connect_caveats(&t.caveats);
    assert!(
        t.contains(&if_text.to_owned()) && t.contains(&alter_text.to_owned()),
        "{t:?}"
    );
}

#[test]
fn dense_and_sparse_index_join_alike() {
    // many pins for the names of the deck: the index is an array by name
    // id (see `netkey`); few: a map. Both file the joined pins under the
    // kept node, in line order.
    let mut dense = String::from("* t\n.connect a b\n.connect 0 c\n");
    for k in 0..200 {
        dense.push_str(&format!(
            "R{k} {} {} 1\n",
            ["a", "b", "c"][k % 3],
            ["b", "c", "a"][k % 3]
        ));
    }
    let (_deck, net) = load_text("dense", &dense);
    let a = info(&net, "", "b");
    assert_eq!((a.net.as_str(), a.total), ("a", 267));
    let c = info(&net, "", "c");
    assert!(c.is_ground);
    assert_eq!(c.total, 133);
    let order: Vec<String> = a
        .connections
        .items
        .iter()
        .map(|c| c.element.clone())
        .collect();
    let mut sorted = order.clone();
    sorted.sort_by_key(|n| n[1..].parse::<u32>().unwrap());
    assert_eq!(order, sorted);
    let (_deck, sparse) = load_text(
        "sparse",
        "* t\n.connect a b\n.connect 0 c\nR0 a b 1\nR1 b c 1\nR2 c a 1\n",
    );
    assert_eq!(info(&sparse, "", "b").total, 4);
    assert_eq!(info(&sparse, "", "c").total, 2);
}

/// The probe decks of `scripts/hspice_kit/connect` load, and give the
/// answers that its README lists under "netlist-db": those of HSPICE.
#[test]
fn probe_kit_answers() {
    let kit = repo("scripts/hspice_kit/connect");
    let deck = |name: &str| common::load(kit.join(name).join("deck.sp"));
    let codes = |net: &Netlist| -> Vec<&'static str> {
        common::all_diags(net)
            .iter()
            .map(|d| d.code)
            .filter(|c| c.starts_with("connect") || *c == "unknown_command")
            .collect()
    };
    let mut decks = 0;
    for entry in std::fs::read_dir(&kit).unwrap() {
        let path = entry.unwrap().path();
        if path.is_dir() {
            decks += 1;
            assert!(path.join("deck.sp").is_file(), "{}", path.display());
        }
    }
    assert_eq!(decks, 42);
    for (name, asked, kept) in [
        ("connect_basic", "b", "a"),
        ("connect_chain", "c", "a"),
        ("connect_chain_rev", "a", "b"),
        ("connect_second_kept", "c", "a"),
        ("connect_first_replaced", "c", "a"),
        ("connect2_two_groups", "d", "a"),
        ("connect2_groups_rev", "c", "a"),
        ("connect2_group_sizes", "e", "a"),
        ("connect_repeated", "b", "a"),
        ("connect_ground_first", "n", "0"),
        ("connect3_ground_group_second", "b", "0"),
        ("connect_if_true", "b", "a"),
        ("connect_short_form", "b", "a"),
        ("connect2_con", "b", "a"),
        ("connect2_connec", "b", "a"),
        ("connect3_co", "b", "a"),
    ] {
        let net = deck(name);
        assert_eq!(info(&net, "", asked).net, kept, "{name}");
        assert!(codes(&net).is_empty(), "{name}: {:?}", codes(&net));
    }
    for (name, scope, asked, kept) in [
        ("connect2_global_used", "x1", "vdd", "n"),
        ("connect3_global_joins_group", "x1", "vdd", "n"),
        ("connect3_global_first", "x1", "n", "vdd"),
        ("connect2_two_globals_used", "x1", "vss", "vdd"),
        ("connect2_two_globals_used", "", "vss", "vss"),
        ("connect_port_internal", "x1", "p", "n"),
        ("connect_subckt_twice", "x2", "p", "n"),
        ("connect_dspf", "xi", "yy", "Y"),
    ] {
        assert_eq!(info(&deck(name), scope, asked).net, kept, "{name}");
    }
    for (name, code) in [
        ("connect_same_node", "connect_same_node"),
        ("connect_case", "connect_same_node"),
        ("connect_two_ports", "connect_ports"),
        ("connect_hier_name", "connect_hier_name"),
        ("connect_one_name", "connect_form"),
        ("connect_three_names", "connect_form"),
        ("connect_key_value", "connect_form"),
        ("connect3_connects", "unknown_command"),
        ("connect_unused_node", "connect_unused"),
        ("connect2_unused_first", "connect_unused"),
        ("connect_global", "connect_unused"),
        ("connect_two_globals", "connect_unused"),
    ] {
        assert_eq!(codes(&deck(name)), [code], "{name}");
    }
    // nothing joined when a name is not used
    for (name, scope, asked) in [
        ("connect_unused_node", "", "b"),
        ("connect2_unused_first", "", "b"),
        ("connect_global", "x1", "n"),
        ("connect_two_globals", "", "vss"),
        ("connect3_through_unused", "", "b"),
        ("connect_if_false", "", "b"),
    ] {
        let i = info(&deck(name), scope, asked);
        assert_eq!((i.net.as_str(), i.total), (asked, 1), "{name}");
    }
    assert_eq!(
        codes(&deck("connect3_through_unused")),
        ["connect_unused", "connect_unused"]
    );
    assert_eq!(info(&deck("connect3_used_by_x"), "", "b").net, "a");
    // the branch that HSPICE takes, and not the other one
    let if_else = deck("connect2_if_false_used");
    assert_eq!(info(&if_else, "", "b").net, "a");
    assert_eq!(info(&if_else, "", "c").net, "c");
    assert!(codes(&if_else).is_empty());
    // ground replaced: HSPICE rejects the deck; the answers read ground
    for name in ["connect_ground_second", "connect3_ground_joins_group"] {
        let net = deck(name);
        assert_eq!(codes(&net), ["connect_ground"], "{name}");
        assert!(info(&net, "", "a").is_ground == (name != "connect_ground_second"));
    }
    assert!(info(&deck("connect_ground_second"), "", "n").is_ground);
    // the `.alter` statement is not applied
    let alter = deck("connect_alter");
    assert_eq!(info(&alter, "", "cc").total, 1);
    assert_eq!(info(&alter, "", "1").net, "1");
}
