//! Decks for the tests, written under the target directory.
use netlist_check::design::{Cell, Design};
use std::path::{Path, PathBuf};

/// The file of the deck `text`, for the test `name`.
pub fn deck(name: &str, text: &str) -> PathBuf {
    let dir = Path::new(env!("CARGO_TARGET_TMPDIR")).join("decks");
    std::fs::create_dir_all(&dir).unwrap();
    let path = dir.join(format!("{name}.sp"));
    std::fs::write(&path, text).unwrap();
    path
}

/// The design of the top level of the deck `text`.
pub fn design(name: &str, text: &str) -> Design {
    netlist_check::load(&deck(name, text), None).unwrap()
}

/// The cells of `design` with the subckt name `name`.
#[allow(dead_code)]
pub fn cells<'d>(design: &'d Design, name: &str) -> Vec<&'d Cell> {
    design.cells.iter().filter(|c| &*c.name == name).collect()
}
