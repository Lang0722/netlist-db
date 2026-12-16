//! What the editor shows in the text, between its words.
//!
//! After a value that is written as an expression, what it evaluates to.
//! A value is shown only where it is one value: at the top level, and in
//! a subckt that has one instance.
//!
//! Before a node of an `X` line, the name of the port that it connects
//! (`a:`): the nodes of an `X` line are known by their place only, so a
//! line of twenty nodes cannot be read without the `.subckt` line next to
//! it.
use crate::{
    deck::{Deck, Place},
    evaluate::{Blocked, EvalKey, Scoped, element_path, engineering},
    index::{SiteKind, ValueKey, ValueOwner, ValueSite},
    lines::Position,
    resolve::{Asked, find},
};
use netlist_query::ElementParams;
use std::{collections::HashMap, path::Path};

/// The most hints of each kind in one answer
const MAX_HINTS: usize = 400;

/// What a hint says
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum HintKind {
    /// What the value before it evaluates to
    Value,
    /// The port of the node after it
    PinName,
}

/// A text to show at byte `offset` of file `file`
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Hint {
    pub file: usize,
    pub offset: usize,
    pub label: String,
    pub kind: HintKind,
}

/// The names of the ports of the `X` lines of the lines `from` to `to` of
/// the document `path` of `deck`, each before its node. A node that has
/// the name of its port gets none, and a node past the ports of the
/// subckt, or of a subckt that is not defined, has none to get.
pub fn pin_names(deck: &Deck, path: &Path, from: Position, to: Position) -> Vec<Hint> {
    let mut hints = Vec::new();
    for file in deck.files_of(path) {
        let text = &deck.files[file].text;
        let lines = deck.lines(file);
        let (first, end) = lines.file_lines();
        if to.line < first || from.line >= end {
            continue;
        }
        let start = lines.offset(text, from).unwrap_or(0);
        let stop = lines.offset(text, to).unwrap_or(text.len());
        for site in deck.index.sites_in(file, start, stop.max(start)) {
            if hints.len() >= MAX_HINTS {
                return hints;
            }
            let SiteKind::Pin { callee, at, .. } = site.kind else {
                continue;
            };
            let node = deck.text(file, &site.span);
            let pin = Asked::Pin {
                node: node.to_owned(),
                callee: deck.text(file, &callee).to_owned(),
                at,
                level: Some(site.level),
            };
            let Some(port) = find(deck, &pin, true) else {
                continue;
            };
            let port = deck.text(port.file, &port.span);
            if !port.eq_ignore_ascii_case(node) {
                hints.push(Hint {
                    file,
                    offset: site.span.start,
                    label: format!("{port}:"),
                    kind: HintKind::PinName,
                });
            }
        }
    }
    hints
}

/// The hints of the lines `from` to `to` of the document `path` of `deck`.
/// `scope` gives the scopes of a place of the deck. `Err`: the evaluation
/// that the hints wait for.
pub fn hints<'a>(
    deck: &Deck,
    path: &Path,
    from: Position,
    to: Position,
    scope: &mut dyn FnMut(Place) -> Result<Scoped<'a>, Blocked>,
) -> Result<Vec<Hint>, EvalKey> {
    let mut hints = Vec::new();
    // the one scope of each level that has one
    let mut scopes: HashMap<usize, Option<Scoped<'a>>> = HashMap::new();
    // the parameters of the last element asked for, by its path
    let mut element: Option<(String, Option<ElementParams>)> = None;
    for file in deck.files_of(path) {
        let text = &deck.files[file].text;
        let lines = deck.lines(file);
        let (first, end) = lines.file_lines();
        if to.line < first || from.line >= end {
            continue;
        }
        let start = lines.offset(text, from).unwrap_or(0);
        let stop = lines.offset(text, to).unwrap_or(text.len());
        for site in deck.index.values_in(file, start, stop.max(start)) {
            if hints.len() >= MAX_HINTS {
                return Ok(hints);
            }
            let owner = match site.owner {
                ValueOwner::Param { name } => name,
                ValueOwner::Element { element, .. } => element,
            };
            let place = Place {
                file,
                offset: owner.start,
            };
            let Some(level) = deck.index.level_at(file, owner.start) else {
                continue;
            };
            let one = match scopes.get(&level) {
                Some(one) => one,
                None => {
                    let one = match scope(place) {
                        Ok(scoped) if scoped.paths.len() == 1 => Some(scoped),
                        Ok(_) | Err(Blocked::Failed(_) | Blocked::NoInstance) => None,
                        Err(Blocked::Wait(key)) => return Err(key),
                    };
                    scopes.entry(level).or_insert(one)
                }
            };
            let Some(scoped) = one else {
                continue;
            };
            if let Some(value) = value_of(deck, file, &site, scoped, &mut element) {
                hints.push(Hint {
                    file,
                    offset: site.end,
                    label: format!("= {}", engineering(value)),
                    kind: HintKind::Value,
                });
            }
        }
    }
    Ok(hints)
}

/// The value of `site` of file `file` in the one scope of `scoped`
fn value_of(
    deck: &Deck,
    file: usize,
    site: &ValueSite,
    scoped: &Scoped,
    last: &mut Option<(String, Option<ElementParams>)>,
) -> Option<f64> {
    let path = &scoped.paths[0];
    match site.owner {
        ValueOwner::Param { name } => {
            let name = deck.text(file, &name);
            scoped.net.resolve_param(path, name).ok()?.value
        }
        ValueOwner::Element { element, key } => {
            let name = deck.text(file, &element);
            let element_path = element_path(path, name);
            if last
                .as_ref()
                .is_none_or(|(known, _)| *known != element_path)
            {
                let params = scoped.net.resolve_element(&element_path).ok();
                *last = Some((element_path, params));
            }
            let params = last.as_ref()?.1.as_ref()?;
            let key = match key {
                // (the answers name the value of an R, C or L line by its letter)
                ValueKey::Main => name.get(..1)?,
                ValueKey::Named(key) => deck.text(file, &key),
            };
            params
                .params
                .iter()
                .find(|p| p.name.eq_ignore_ascii_case(key))?
                .value
        }
    }
}
