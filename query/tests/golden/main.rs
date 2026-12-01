//! Parameter resolution, checked against the HSPICE golden corpus
//! (`golden/cases`) and pinned on small decks. One test target; its modules
//! group the tests by topic, and the helpers that several of them use are
//! here.

#[path = "../common/mod.rs"]
mod common;

mod caveats;
mod corpus;
mod evaluation;
mod functions;
mod mosfet;
mod quoting;
mod rcl;
mod scopes;
mod sources;
mod temperature;

use common::{close_golden, load, repo};
use netlist_query::{ElementParams, Level, Netlist, Page, Resolved};
use std::path::Path;

fn golden(case: &str) -> Netlist {
    load(repo(&format!("golden/cases/{case}/deck.sp")))
}

/// The parameter `name` (any letter case) of `ep`.
fn param<'a>(ep: &'a ElementParams, name: &str) -> &'a Resolved {
    ep.params
        .iter()
        .find(|p| p.name.eq_ignore_ascii_case(name))
        .unwrap_or_else(|| panic!("{}: no parameter `{name}` in {ep:?}", ep.path))
}

fn has_param(ep: &ElementParams, name: &str) -> bool {
    ep.params.iter().any(|p| p.name.eq_ignore_ascii_case(name))
}

/// The value of parameter `name` of the element at `path`.
fn value(net: &Netlist, path: &str, name: &str) -> f64 {
    let ep = net.resolve_element(path).unwrap();
    let p = param(&ep, name);
    p.value
        .unwrap_or_else(|| panic!("{path}.{name}: unresolved: {:?}", p.unresolved))
}

fn approx(got: f64, want: f64) {
    assert!(close_golden(got, want), "got {got}, want {want}");
}

fn unresolved(r: &Resolved) -> &str {
    assert!(r.value.is_none(), "{} has a value: {r:?}", r.name);
    r.unresolved
        .as_deref()
        .unwrap_or_else(|| panic!("{}: no reason: {r:?}", r.name))
}

fn caveats_hold(r: &Resolved, part: &str) -> bool {
    r.caveats.iter().any(|c| c.contains(part))
}

/// The lines (`file:line`, the file name only) of the Errors `code` of the
/// load of `net`.
fn error_lines(net: &Netlist, code: &str) -> Vec<String> {
    let d = net.diagnostics(None, &Page::default()).unwrap();
    d.items
        .iter()
        .filter(|x| x.code == code && x.level == Level::Error)
        .map(|x| {
            let loc = x.loc.as_ref().expect("a line");
            let file = Path::new(&loc.file).file_name().unwrap().to_string_lossy();
            format!("{file}:{}", loc.line)
        })
        .collect()
}
