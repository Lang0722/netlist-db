//! The definitions that an included DSPF flattens ([`Flattened`], which
//! `crate::dspf` records at the load), and the reading of a path through
//! the levels that they flatten ([`crate::paths::walk()`] after a miss,
//! [`flat_scope`] for the net queries).
//!
//! A DSPF included as the netlist of a definition names the devices and
//! nets below an instance by their paths joined by its divider
//! (`MXB0/XI0/MN1`, `XB0/mid`), so a path asked by the hierarchy they came
//! from (`xtop.xb0.xi0.mn1`) names no element. The order of the readings:
//!
//! 1. The path as written ([`walk_literal`]). A path that names something
//!    is never read otherwise, with the same work as before.
//! 2. Else, when the deck includes a DSPF: from the deepest `.` to the
//!    root, the part before it that names an instance (or the root) whose
//!    definition a DSPF flattens, and the rest as names joined by its
//!    divider: the longest run of names first, as written, then with the
//!    first letter of its last name in front (`xb0/xi0/mn1` →
//!    `mxb0/xi0/mn1`, the device-letter form of an instance section), then
//!    the shorter runs, whose element must be an `X` line that the rest of
//!    the path goes on through. The first reading that names an element
//!    is the answer; it names the element as written, with a caveat.
//! 3. A scope that is no instance ([`flat_scope`], for the net queries):
//!    the deepest such instance whose names start with the rest joined by
//!    the divider (`xtop.xb0` → the names `xb0/…` of `xtop`).
//!
//! A literal `x1.n` and a flattened `x1/n` are both names: the literal one
//! is read first. Not probed in HSPICE.

use super::{
    search::walk_literal,
    walk::{Walk, Want},
};
use crate::{Netlist, intern::Sym, model::DefId, names::FxSet, show::instance_at};
use std::sync::OnceLock;

/// One definition whose netlist is an included DSPF.
#[derive(Debug)]
pub(crate) struct Flattened {
    pub(crate) def: DefId,
    /// The DSPF file, as the deck names it.
    pub(crate) file: String,
    /// Its `*|DIVIDER`.
    pub(crate) divider: char,
    /// The prefixes of the names of the definition that end at a divider
    /// (lowercase, with the divider): of its node names and its element
    /// names, also without their first letter. Those of its parasitic
    /// lines come from the read of the file; the others are added on first
    /// use.
    prefixes: OnceLock<FxSet<Box<str>>>,
    parasitic_prefixes: FxSet<Box<str>>,
}

impl Flattened {
    /// The definition `def` whose netlist is the DSPF `file`, with its
    /// divider and the prefixes of the names of its parasitic lines.
    pub(crate) fn new(
        def: DefId,
        file: String,
        divider: char,
        parasitic_prefixes: FxSet<Box<str>>,
    ) -> Self {
        Flattened {
            def,
            file,
            divider,
            prefixes: OnceLock::new(),
            parasitic_prefixes,
        }
    }

    /// A name of the definition starts with `prefix` (lowercase, ending
    /// with the divider): it is a level that the file flattens.
    pub(crate) fn has_prefix(&self, net: &Netlist, prefix: &str) -> bool {
        self.prefixes
            .get_or_init(|| self.collect_prefixes(net))
            .contains(prefix)
    }

    /// The prefixes of the node and element names of the definition.
    fn collect_prefixes(&self, net: &Netlist) -> FxSet<Box<str>> {
        let d = &net.defs[self.def.idx()];
        let mut names: FxSet<Sym> = d.pins.iter().copied().collect();
        names.extend(d.elements.iter().map(|e| e.name));
        let mut out = self.parasitic_prefixes.clone();
        for s in names {
            add_prefixes(
                &net.syms.name(s).to_ascii_lowercase(),
                self.divider,
                &mut out,
            );
        }
        out
    }
}

/// Adds to `out` the prefixes of `name` (lowercase) that end at `divider`,
/// also those of the name without its first letter (the device-letter form
/// of an instance section, `mxb0/xi0/mn1` for the levels `xb0/xi0/`).
pub(crate) fn add_prefixes(name: &str, divider: char, out: &mut FxSet<Box<str>>) {
    let mut add = |n: &str| {
        for (p, _) in n.match_indices(divider) {
            let prefix = &n[..p + divider.len_utf8()];
            if !out.contains(prefix) {
                out.insert(prefix.into());
            }
        }
    };
    add(name);
    if let Some(c) = name.chars().next() {
        add(&name[c.len_utf8()..]);
    }
}

impl Netlist {
    /// The included DSPF that flattens definition `def`, when there is one.
    pub(crate) fn flattened(&self, def: DefId) -> Option<&Flattened> {
        self.flattened.iter().find(|f| f.def == def)
    }
}

/// A scope inside the levels that a DSPF flattens: the instance whose
/// definition it flattens, and the start of the names of the scope there.
pub(crate) struct FlatScope {
    pub(crate) walk: Walk,
    /// Lowercase, ending with the divider (`xb0/`).
    pub(crate) prefix: String,
    /// The DSPF, and the definition it is the netlist of, as answers show
    /// it.
    pub(crate) file: String,
    pub(crate) def: String,
    /// The instance path of `walk` (`""`: the root).
    pub(crate) at: String,
}

impl FlatScope {
    /// The DSPF and where it is: for the texts.
    pub(crate) fn source(&self) -> String {
        format!(
            "the DSPF `{}`, included as the netlist of `{}`, flattens the levels below {}",
            self.file,
            self.def,
            instance_at(&self.at)
        )
    }

    /// The caveat of an answer in this scope for `asked`.
    pub(crate) fn caveat(&self, asked: &str) -> String {
        format!(
            "`{}` is no instance: {}, so the answer is in {} with the names that start with `{}` (not probed in HSPICE)",
            asked.trim().to_ascii_lowercase(),
            self.source(),
            instance_at(&self.at),
            self.prefix
        )
    }
}

/// One way to split a path: an instance (or the root), and the names of
/// the rest.
struct Split<'p> {
    /// The path before the `.` (`""`: the root).
    at: &'p str,
    /// The names after it.
    rest: Vec<&'p str>,
}

/// The places where a path `full` can leave the instances for the names
/// of a definition: at each `.`, the deepest first, then at the root. Each
/// is the instance path before it (`""`: the root) and where the rest
/// starts. The readings through a flattened level and the parasitic
/// elements of an included DSPF (`crate::dspf`) both split so.
pub(crate) fn scope_cuts(full: &str) -> impl Iterator<Item = (&str, usize)> {
    full.rmatch_indices('.')
        .map(|(p, _)| p)
        .chain(std::iter::once(0))
        .map(move |p| if p == 0 { ("", 0) } else { (&full[..p], p + 1) })
}

/// The splits of `full` (see [`scope_cuts`]) whose rest has no empty name.
fn splits(full: &str) -> impl Iterator<Item = Split<'_>> {
    scope_cuts(full).filter_map(move |(at, start)| {
        let rest: Vec<&str> = full[start..].split('.').collect();
        rest.iter()
            .all(|r| !r.is_empty())
            .then_some(Split { at, rest })
    })
}

/// The device-letter form of an instance section: a device below `X`
/// instances is written with its element letter in front of its path
/// (`MXB0/XI0/MN1` for the device `MN1` of `XB0/XI0`). `names` (names
/// joined by the divider) with that letter (the first letter of its last
/// name) in front.
pub(crate) fn with_device_letter(names: &str, divider: char) -> Option<String> {
    let last = names.rsplit(divider).next()?;
    last.chars().next().map(|c| format!("{c}{names}"))
}

/// `path` (names joined by `divider`) without its device letter (see
/// [`with_device_letter`]): when it holds the divider, and its first
/// letter is the first letter of its last name.
pub(crate) fn without_device_letter(path: &str, divider: char) -> Option<&str> {
    let (_, last) = path.rsplit_once(divider)?;
    let letter = path.chars().next()?;
    (letter.is_ascii_alphabetic() && last.starts_with(letter)).then(|| &path[letter.len_utf8()..])
}

/// The instance (or the root) that `at` names when a DSPF flattens its
/// definition: the walk and the DSPF.
fn flattened_at<'n>(net: &'n Netlist, at: &str) -> Option<(Walk, &'n Flattened)> {
    let w = walk_literal(net, at, Want::Instance).ok()?;
    let def: DefId = if at.is_empty() {
        w.levels.first()?.def()
    } else {
        w.end_instance()?.def()
    };
    let f = net.flattened(def)?;
    Some((w, f))
}

/// `full`, which names nothing as written, read through the levels that a
/// DSPF flattens (see the module doc): the walk of the first reading that
/// names an element, with a caveat.
pub(super) fn reread(net: &Netlist, full: &str, want: Want) -> Option<Walk> {
    let full = full.trim();
    for split in splits(full) {
        let Some((_, f)) = flattened_at(net, split.at) else {
            continue;
        };
        let div = f.divider.to_string();
        for j in (1..=split.rest.len()).rev() {
            let joined = split.rest[..j].join(&div);
            let letter = with_device_letter(&joined, f.divider);
            for name in std::iter::once(joined.clone()).chain(letter) {
                let mut parts: Vec<&str> = Vec::new();
                if !split.at.is_empty() {
                    parts.push(split.at);
                }
                parts.push(&name);
                parts.extend(&split.rest[j..]);
                let read = parts.join(".");
                if let Ok(mut w) = walk_literal(net, &read, want) {
                    w.caveats.insert(
                        0,
                        format!(
                            "`{}` names no element as written: it is read as `{}`, because the DSPF `{}`, included as the netlist of `{}`, flattens the levels below {} into names joined by `{}` (its `*|DIVIDER`; not probed in HSPICE)",
                            full.to_ascii_lowercase(),
                            w.path,
                            f.file,
                            net.def_display(f.def),
                            instance_at(&split.at.to_ascii_lowercase()),
                            f.divider
                        ),
                    );
                    return Some(w);
                }
            }
        }
    }
    None
}

/// The scope `full`, which names no instance, read as a level that a DSPF
/// flattens (see the module doc).
pub(crate) fn flat_scope(net: &Netlist, full: &str) -> Option<FlatScope> {
    if net.flattened.is_empty() {
        return None;
    }
    let full = full.trim();
    for split in splits(full) {
        let Some((w, f)) = flattened_at(net, split.at) else {
            continue;
        };
        let div = f.divider.to_string();
        let prefix = format!("{}{div}", split.rest.join(&div)).to_ascii_lowercase();
        if f.has_prefix(net, &prefix) {
            return Some(FlatScope {
                at: w.path.clone(),
                walk: w,
                prefix,
                file: f.file.clone(),
                def: net.def_display(f.def),
            });
        }
    }
    None
}

#[cfg(test)]
mod tests {
    use super::splits;

    #[test]
    fn splits_deepest_first() {
        let got: Vec<(&str, Vec<&str>)> = splits("x1.x2.m3").map(|s| (s.at, s.rest)).collect();
        assert_eq!(
            got,
            [
                ("x1.x2", vec!["m3"]),
                ("x1", vec!["x2", "m3"]),
                ("", vec!["x1", "x2", "m3"])
            ]
        );
        assert_eq!(splits("a..b").count(), 1);
    }
}
