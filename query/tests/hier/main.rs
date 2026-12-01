//! Hierarchy, counts, subcircuit queries and instance paths. One test target;
//! its modules group the tests by topic, and the helpers that several of them
//! use are here.

#[path = "../common/mod.rs"]
mod common;

mod counts;
mod cycles;
mod line_checks;
mod nested;
mod paths;
mod queries;
mod subckt_text;
mod unresolved;
mod walk_cost;

use common::{all_diags, all_page};
use netlist_query::{
    ChildCall, Diagnostic, ElementInfo, Level, LoadOptions, Netlist, SubcktRow, SubcktSort,
};
use std::path::Path;

fn load_top(path: impl AsRef<Path>, top: &str) -> Netlist {
    Netlist::load(&LoadOptions {
        top: Some(top.to_owned()),
        ..LoadOptions::new(path.as_ref().to_path_buf())
    })
    .unwrap()
}

/// The diagnostics of level Error or Warning.
fn problems(net: &Netlist) -> Vec<Diagnostic> {
    all_diags(net)
        .into_iter()
        .filter(|d| d.level != Level::Info)
        .collect()
}

/// Every row of `list_subckts`, by name.
fn rows(net: &Netlist) -> Vec<SubcktRow> {
    let p = net
        .list_subckts(None, SubcktSort::Name, &all_page())
        .unwrap();
    assert!(p.next_cursor.is_none());
    p.items
}

/// The row of `list_subckts` named `name`.
fn row(net: &Netlist, name: &str) -> SubcktRow {
    let p = net
        .list_subckts(Some(name), SubcktSort::Name, &all_page())
        .unwrap();
    p.items
        .iter()
        .find(|r| r.name == name)
        .cloned()
        .unwrap_or_else(|| panic!("no row {name}: {:#?}", p.items))
}

fn copies(net: &Netlist, name: &str) -> Option<u64> {
    row(net, name).copies
}

fn info(net: &Netlist, path: &str) -> ElementInfo {
    net.element_info(path)
        .unwrap_or_else(|e| panic!("element_info({path}): {e}"))
}

/// The `binds_to` of `c` (the hierarchy was analysed).
fn binds(c: &ChildCall) -> Vec<&str> {
    c.binds_to
        .as_deref()
        .expect("analysed")
        .iter()
        .map(String::as_str)
        .collect()
}

fn expanded(net: &Netlist, kind: &str) -> u64 {
    let s = net.summary();
    let map = s.expanded_devices.expect("expanded device totals");
    map.get(kind).copied().unwrap_or(0)
}
