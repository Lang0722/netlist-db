//! The names of dot commands: the short forms HSPICE reads, and the commands it
//! knows.
use nom::{Parser, character::char};

use super::tokens::key_str;
use crate::span::LocatedSpan;

/// HSPICE commands kept verbatim (in [`LocalAST::unknown`]) without a warning,
/// including the short forms `.mea`, `.prot` and `.unpr` used in vendor model
/// kits. Other unknown commands are kept as well, with a warning.
///
/// [`LocalAST::unknown`]: crate::parse_tree::LocalAST::unknown
pub(super) const KNOWN_COMMANDS: &[&str] = &[
    "ac",
    "acphasenoise",
    "alias",
    "alter",
    "appendmodel",
    "biaschk",
    "check",
    "connect",
    "dc",
    "dcmatch",
    "dcvolt",
    "del",
    "dellib",
    "design_exploration",
    "disto",
    "dout",
    "ebd",
    "element_variation",
    "end_element_variation",
    "end_global_variation",
    "end_local_variation",
    "end_variation",
    "envelope",
    "fft",
    "four",
    "fsoptions",
    "func",
    "global",
    "global_variation",
    "graph",
    "hb",
    "hbac",
    "hblin",
    "hblsp",
    "hbnoise",
    "hbosc",
    "hbxf",
    "hdl",
    "ibis",
    "icm",
    "if",
    "layerstack",
    "lin",
    "load",
    "local_variation",
    "lprint",
    "lstb",
    "malias",
    "material",
    "mea",
    "meas",
    "measure",
    "mosra",
    "mosraprint",
    "noise",
    "op",
    "pat",
    "pkg",
    "plot",
    "power",
    "powerdc",
    "print",
    "probe",
    "prot",
    "protect",
    "pz",
    "sample",
    "save",
    "sens",
    "shape",
    "sn",
    "snac",
    "snft",
    "snnoise",
    "snosc",
    "snxf",
    "stateye",
    "stim",
    "surge",
    "sweepblock",
    "temp",
    "temperature",
    "tf",
    "title",
    "tran",
    "trannoise",
    "unpr",
    "unprot",
    "unprotect",
    "variation",
    "vec",
    "verilog",
    "width",
];

/// The commands whose short forms HSPICE reads: the word, the shortest start of
/// it that names it, and the end of its form (a longer word is another word).
/// (Measured, decks `ab_*`: `.subc` is `.subckt`, `.subckts` is an unknown
/// command.)
const SHORT_FORMS: &[(&str, usize, &str)] = &[
    ("alter", 3, "alter"),
    ("data", 2, "data"),
    ("else", 3, "else"),
    ("elseif", 5, "elseif"),
    ("enddata", 4, "enddata"),
    ("endif", 4, "endif"),
    ("include", 2, "include"),
    ("lib", 2, "lib"),
    ("macro", 2, "macro"),
    ("model", 2, "model"),
    ("option", 3, "options"),
    ("param", 2, "parameters"),
    ("protect", 4, "protect"),
    ("subckt", 2, "subckt"),
    ("temp", 2, "temperatures"),
    ("unprot", 2, "unprotects"),
];

/// The command that `cmd`, a lowercase dot-command, stands for
pub fn canonical_cmd(cmd: &str) -> &str {
    SHORT_FORMS
        .iter()
        .find(|(_, shortest, longest)| cmd.len() >= *shortest && longest.starts_with(cmd))
        .map_or(cmd, |(word, ..)| word)
}

/// The dot-command keyword at the start of `i` (`.SUBCKT x` → `SUBCKT`).
#[inline]
pub(super) fn dot_cmd(i: LocatedSpan<'_>) -> Option<&str> {
    (char('.'), key_str)
        .parse_complete(i)
        .ok()
        .map(|(_, (_, (cmd, _)))| cmd)
}
