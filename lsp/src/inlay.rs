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
    lines::Position,
};
use netlist_query::{
    ElementParams,
    editor::{Span, ValueSite, value_owner},
    language,
};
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
/// the document `path` of `deck`, each before its node (the engine's: a
/// node that has the name of its port gets none, nor one past the ports of
/// its subckt). `wait`: an answer that needs the hierarchy facts of the
/// deck waits for them. `None`: it waits.
pub fn pin_names(
    deck: &Deck,
    path: &Path,
    from: Position,
    to: Position,
    wait: bool,
) -> Option<Vec<Hint>> {
    let Some(file) = deck.files_of(path).next() else {
        return Some(Vec::new());
    };
    let place = deck.language_place(Place { file, offset: 0 });
    let (from, to) = (deck.text_place(path, from), deck.text_place(path, to));
    let answer = language::pin_names(&place, from, to, wait);
    if answer.get("waits").is_some() {
        return None;
    }
    let names = answer["names"].as_array().into_iter().flatten();
    Some(
        names
            .map(|name| Hint {
                file: name["file"].as_u64().unwrap_or_default() as usize,
                offset: name["offset"].as_u64().unwrap_or_default() as usize,
                label: name["label"].as_str().unwrap_or_default().to_owned(),
                kind: HintKind::PinName,
            })
            .collect(),
    )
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
        let (first, end) = deck.file_lines(file);
        if to.line < first || from.line >= end {
            continue;
        }
        let start = deck.offset(file, from).unwrap_or(0);
        let stop = deck.offset(file, to).unwrap_or(text.len());
        for site in deck.values_in(file, start, stop.max(start)) {
            if hints.len() >= MAX_HINTS {
                return Ok(hints);
            }
            let place = Place {
                file,
                offset: site.owner_start as usize,
            };
            let Some(level) = deck.level_at(file, place.offset) else {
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
            if let Some(value) = value_of(deck, file, site, scoped, &mut element) {
                hints.push(Hint {
                    file,
                    offset: site.end as usize,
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
    let owner = Span {
        start: site.owner_start as usize,
        len: site.owner_len as usize,
    };
    let name = deck.text(file, &owner);
    if site.owner_kind == value_owner::PARAM {
        return scoped.net.resolve_param(path, name).ok()?.value;
    }
    let element_path = element_path(path, name);
    if last
        .as_ref()
        .is_none_or(|(known, _)| *known != element_path)
    {
        let params = scoped.net.resolve_element(&element_path).ok();
        *last = Some((element_path, params));
    }
    let params = last.as_ref()?.1.as_ref()?;
    let key = match site.owner_kind {
        // (the answers name the value of an R, C or L line by its letter)
        value_owner::ELEMENT => name.get(..1)?,
        _ => deck.text(
            file,
            &Span {
                start: site.key_start as usize,
                len: site.key_len as usize,
            },
        ),
    };
    params
        .params
        .iter()
        .find(|p| p.name.eq_ignore_ascii_case(key))?
        .value
}
