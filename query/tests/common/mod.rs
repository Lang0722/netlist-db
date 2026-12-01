//! The helpers that the test targets share: decks written for a test, the
//! golden corpus, diagnostics and number comparisons. Each target includes
//! this module (`mod common;`, or `#[path = "../common/mod.rs"] mod common;`
//! from a target in a directory) and uses only some of the helpers, so the
//! others are dead code in that target.
#![allow(dead_code)]

use netlist_query::{Diagnostic, Level, LoadOptions, NetInfo, Netlist, Page};
use serde_json::Value;
use std::path::{Path, PathBuf};

/// The path of `rel` in the repository.
pub fn repo(rel: &str) -> PathBuf {
    Path::new(env!("CARGO_MANIFEST_DIR")).join("..").join(rel)
}

// ---- decks ----

/// A deck written by `write_deck`. It derefs to the path of its first
/// file. Its directory belongs to this test target and this process, so
/// two test runs at the same time (in one target directory) do not share
/// it. The directory is removed on drop.
pub struct Deck {
    pub dir: PathBuf,
    pub main: PathBuf,
}

impl Drop for Deck {
    fn drop(&mut self) {
        _ = std::fs::remove_dir_all(&self.dir);
    }
}

impl std::ops::Deref for Deck {
    type Target = Path;
    fn deref(&self) -> &Path {
        &self.main
    }
}

impl AsRef<Path> for Deck {
    fn as_ref(&self) -> &Path {
        &self.main
    }
}

/// Writes `files` (name, text) into a new directory for test `name`. The
/// directory is in a folder named after the test target (`dspf`, `hier`,
/// ...), and its name ends with the process id.
pub fn write_deck(name: &str, files: &[(&str, &str)]) -> Deck {
    let dir = Path::new(env!("CARGO_TARGET_TMPDIR"))
        .join(env!("CARGO_CRATE_NAME"))
        .join(format!("{name}-{}", std::process::id()));
    _ = std::fs::remove_dir_all(&dir);
    std::fs::create_dir_all(&dir).unwrap();
    for (file, text) in files {
        std::fs::write(dir.join(file), text).unwrap();
    }
    let main = dir.join(files[0].0);
    Deck { dir, main }
}

/// Loads the deck at `path`. It panics with the path when the load fails.
pub fn load(path: impl AsRef<Path>) -> Netlist {
    Netlist::load(&LoadOptions::new(path.as_ref().to_path_buf()))
        .unwrap_or_else(|e| panic!("{}: {e}", path.as_ref().display()))
}

/// Writes `text` as `main.sp` for test `name`, and loads it. Keep the
/// `Deck` while the test reads the files.
pub fn load_text(name: &str, text: &str) -> (Deck, Netlist) {
    let deck = write_deck(name, &[("main.sp", text)]);
    let net = load(&deck.main);
    (deck, net)
}

// ---- the golden corpus ----

/// The `expected.json` of the golden case in directory `dir`.
pub fn expected_in(dir: &Path) -> Value {
    let text = std::fs::read_to_string(dir.join("expected.json"))
        .unwrap_or_else(|e| panic!("{}: {e}", dir.display()));
    serde_json::from_str(&text).unwrap()
}

/// The `expected.json` of golden case `case` (`golden/cases/<case>`).
pub fn expected(case: &str) -> Value {
    expected_in(&repo(&format!("golden/cases/{case}")))
}

// ---- answers ----

/// A page of 500 items, more than any test deck gives.
pub fn all_page() -> Page {
    Page {
        limit: 500,
        cursor: None,
    }
}

/// The diagnostics of `level` (of every level with `None`), on one page.
fn diagnostics(net: &Netlist, level: Option<Level>) -> Vec<Diagnostic> {
    let p = net.diagnostics(level, &all_page()).unwrap();
    assert!(p.next_cursor.is_none(), "more than 500 diagnostics");
    p.items
}

/// Every diagnostic of the load.
pub fn all_diags(net: &Netlist) -> Vec<Diagnostic> {
    diagnostics(net, None)
}

/// The diagnostics of level `level`.
pub fn diags_of_level(net: &Netlist, level: Level) -> Vec<Diagnostic> {
    diagnostics(net, Some(level))
}

/// The diagnostics with code `code`.
pub fn with_code(net: &Netlist, code: &str) -> Vec<Diagnostic> {
    all_diags(net)
        .into_iter()
        .filter(|d| d.code == code)
        .collect()
}

/// The diagnostics of `diags` with code `code`.
pub fn of_code<'a>(diags: &'a [Diagnostic], code: &str) -> Vec<&'a Diagnostic> {
    diags.iter().filter(|d| d.code == code).collect()
}

/// (element, pin role) of each connection.
pub fn pins(i: &NetInfo) -> Vec<(String, String)> {
    i.connections
        .items
        .iter()
        .map(|c| (c.element.to_ascii_lowercase(), c.pin_role.clone()))
        .collect()
}

/// The pairs of `v` as owned strings, to compare with [`pins`].
pub fn owned(v: &[(&str, &str)]) -> Vec<(String, String)> {
    v.iter()
        .map(|(a, b)| (a.to_string(), b.to_string()))
        .collect()
}

// ---- numbers ----

/// `a` and `b` differ by at most `rel` times the larger magnitude.
pub fn close_rel(a: f64, b: f64, rel: f64) -> bool {
    (a - b).abs() <= rel * a.abs().max(b.abs())
}

/// `a` and `b` agree to 12 digits: a number that the tool computes, against
/// the same number written in the test.
pub fn close(a: f64, b: f64) -> bool {
    close_rel(a, b, 1e-12)
}

/// The golden tolerance: |got - want| <= 2e-4 * max(|want|, 1e-30). The
/// listings of HSPICE print 5 digits.
pub fn close_golden(got: f64, want: f64) -> bool {
    (got - want).abs() <= 2e-4 * want.abs().max(1e-30)
}
