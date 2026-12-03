//! `.connect`: the statements in `subckt_info` and `summary`, and the nets
//! that they join in `net_info`, `trace_net` and `element_info`. HSPICE was
//! not run on these forms: the rules are the manual's (see
//! `golden/NOTES.md`, "Choices not probed", `.connect`).

use netlist_query::ConnectStmt;

mod common;
use common::{all_page, load_text};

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
