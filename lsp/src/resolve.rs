//! From a place in a text to the definition that it names: what the cursor
//! is on ([`asked`]), where a deck defines it ([`find`]), and the places
//! that name a definition ([`references`]).
use crate::{
    deck::{Deck, Place},
    index::{DefKind, SiteKind},
};
use netlist_db::Span;

/// What the text at a place asks for
#[derive(Debug, Clone)]
pub enum Asked {
    /// An include line: the file it reads (by `ParsedId`), when it was read
    Include(Option<usize>),
    /// The node `node`, number `at` (from 0), of an `X` line in `level`
    /// that calls `callee`
    Pin {
        node: String,
        callee: String,
        at: u32,
        level: Option<usize>,
    },
    /// The name of an element (its first word) or the key of one of its
    /// parameters, in `level`
    Element { name: String, level: usize },
    /// A node of an element, in `level`
    Node { name: String, level: usize },
    /// The key `name` of a `key=value` of the `X` line `element` in
    /// `level`, which calls `callee`: a parameter of that subckt
    CalleeParam {
        name: String,
        callee: String,
        element: String,
        level: usize,
    },
    /// An argument of a `.param` function, in its header or its body:
    /// where the header names it
    Argument { file: usize, span: Span },
    /// A name that can be a definition of one of `kinds`, tried in order,
    /// for a reader in `level`
    Name {
        name: String,
        kinds: Vec<DefKind>,
        level: Option<usize>,
    },
}

/// A text of a deck: a file of it and a span in that file.
#[derive(Debug, Clone, Copy)]
pub struct Found {
    pub file: usize,
    pub span: Span,
    /// The definition, when the text is the name of one
    pub def: Option<usize>,
}

/// The characters of a name that an expression can hold
fn in_plain_name(c: char) -> bool {
    c.is_alphanumeric() || c == '_'
}

/// The characters of the name of a node, a subckt or a model
fn in_wide_name(c: char) -> bool {
    in_plain_name(c) || "!#%[]<>/.:~$".contains(c)
}

/// The word of `text` at byte `offset`, made of the characters of `part`
fn word_at(text: &str, offset: usize, part: fn(char) -> bool) -> Option<(usize, usize)> {
    if !text.is_char_boundary(offset) {
        return None;
    }
    let start = text[..offset]
        .char_indices()
        .rev()
        .take_while(|(_, c)| part(*c))
        .last()
        .map_or(offset, |(at, _)| at);
    let end = text[offset..]
        .char_indices()
        .find(|(_, c)| !part(*c))
        .map_or(text.len(), |(at, _)| offset + at);
    (start < end).then_some((start, end))
}

/// Whether the word that starts at byte `start` of `line` stands in an
/// expression: inside quotes, or right after an operator or a `=`.
fn in_expression(line: &str, start: usize) -> bool {
    let before = &line[..start];
    let quotes = before.chars().filter(|c| matches!(c, '\'' | '"')).count();
    quotes % 2 == 1
        || before.trim_end().ends_with([
            '=', '(', ',', '*', '+', '-', '/', '?', ':', '<', '>', '&', '|', '!',
        ])
}

/// The output variables of HSPICE whose argument is a node or an element:
/// `v(out)`, `i(r1)`, and their parts (`vm`, `vdb`, `i1`, …)
const OUTPUT_VARIABLES: [&str; 17] = [
    "v", "vm", "vr", "vi", "vp", "vdb", "vt", "i", "im", "ir", "ii", "ip", "idb", "i1", "i2", "i3",
    "i4",
];

/// Whether the word that starts at byte `start` of `line` is an argument
/// of an output variable (`a` of `v(a)`, also in an expression): a node,
/// not a parameter.
fn in_output_variable(line: &str, start: usize) -> bool {
    let before = &line[..start];
    // the `(` that is open at the word
    let mut closed = 0;
    let open = before.char_indices().rev().find(|(_, c)| match c {
        ')' => {
            closed += 1;
            false
        }
        '(' if closed > 0 => {
            closed -= 1;
            false
        }
        '(' => true,
        _ => false,
    });
    let Some((open, _)) = open else {
        return false;
    };
    let name_start = before[..open]
        .char_indices()
        .rev()
        .take_while(|(_, c)| c.is_ascii_alphanumeric())
        .last()
        .map_or(open, |(at, _)| at);
    let name = before[name_start..open].to_ascii_lowercase();
    OUTPUT_VARIABLES.contains(&name.as_str())
}

/// What the text at `place` of `deck` asks for; `None` in a comment line
/// and where there is no word.
pub fn asked(deck: &Deck, place: Place) -> Option<Asked> {
    let text = &deck.files[place.file].text;
    let index = &deck.index;
    let level = index.level_at(place.file, place.offset);
    let (line_start, line_end) = deck.lines(place.file).line_span(text, place.offset);
    let line = &text[line_start..line_end];
    // the node at the place, when the word there is the argument of an
    // output variable
    let probed = |level: usize| {
        let (start, end) = word_at(text, place.offset, in_wide_name)?;
        in_output_variable(line, start.checked_sub(line_start)?).then(|| Asked::Node {
            name: text[start..end].to_owned(),
            level,
        })
    };
    if let Some(site) = index.site_at(place.file, place.offset) {
        let name = |span: &Span| deck.text(place.file, span).to_owned();
        return Some(match site.kind {
            SiteKind::Callee => Asked::Name {
                name: name(&site.span),
                kinds: vec![DefKind::Subckt],
                level: Some(site.level),
            },
            SiteKind::Model => Asked::Name {
                name: name(&site.span),
                kinds: vec![DefKind::Model, DefKind::Subckt],
                level: Some(site.level),
            },
            SiteKind::Element => Asked::Element {
                name: name(&site.span),
                level: site.level,
            },
            SiteKind::Node => Asked::Node {
                name: name(&site.span),
                level: site.level,
            },
            SiteKind::Key {
                element,
                callee: Some(callee),
            } => Asked::CalleeParam {
                name: name(&site.span),
                callee: name(&callee),
                element: name(&element),
                level: site.level,
            },
            // (a parameter of the element itself: it has no definition)
            SiteKind::Key {
                element,
                callee: None,
            } => Asked::Element {
                name: name(&element),
                level: site.level,
            },
            SiteKind::CardKey => return None,
            SiteKind::Function { func } => {
                let (start, end) = word_at(text, place.offset, in_plain_name)?;
                let word = &text[start..end];
                let argument = index
                    .arguments(func)
                    .iter()
                    .find(|a| deck.text(place.file, a).eq_ignore_ascii_case(word));
                match argument {
                    Some(argument) => Asked::Argument {
                        file: place.file,
                        span: *argument,
                    },
                    None => Asked::Name {
                        name: word.to_owned(),
                        kinds: vec![DefKind::Param, DefKind::Func],
                        level: Some(site.level),
                    },
                }
            }
            SiteKind::Expr | SiteKind::ModelOrValue => {
                if let Some(node) = probed(site.level) {
                    return Some(node);
                }
                // (a model name may hold what the name of a parameter
                // does not: `rmod.1`)
                let whole = word_at(text, place.offset, in_wide_name).filter(|(start, end)| {
                    matches!(site.kind, SiteKind::ModelOrValue)
                        && (*start, *end) == (site.span.start, site.span.end())
                });
                let (start, end, kinds) = match whole {
                    Some((start, end)) => {
                        let kinds = vec![DefKind::Model, DefKind::Param, DefKind::Func];
                        (start, end, kinds)
                    }
                    None => {
                        let (start, end) = word_at(text, place.offset, in_plain_name)?;
                        (start, end, vec![DefKind::Param, DefKind::Func])
                    }
                };
                Asked::Name {
                    name: text[start..end].to_owned(),
                    kinds,
                    level: Some(site.level),
                }
            }
            SiteKind::Pin { callee, at } => Asked::Pin {
                node: name(&site.span),
                callee: name(&callee),
                at,
                level: Some(site.level),
            },
        });
    }
    if line.trim_start().starts_with('*') {
        return None;
    }
    let file_line = deck.position(place).line + 1;
    if let Some(include) = index.include_at(place.file, file_line) {
        return Some(Asked::Include(include.target));
    }
    if let Some(node) = level.and_then(probed) {
        return Some(node);
    }
    let (start, end) = word_at(text, place.offset, in_wide_name)?;
    let kinds = if in_expression(line, start - line_start) {
        let (start, end) = word_at(text, place.offset, in_plain_name)?;
        return Some(Asked::Name {
            name: text[start..end].to_owned(),
            kinds: vec![DefKind::Param, DefKind::Func],
            level,
        });
    } else {
        vec![
            DefKind::Port,
            DefKind::Param,
            DefKind::Func,
            DefKind::Subckt,
            DefKind::Model,
        ]
    };
    Some(Asked::Name {
        name: text[start..end].to_owned(),
        kinds,
        level,
    })
}

/// Where `deck` defines what `asked` asks for: the first place of
/// [`find_all`].
pub fn find(deck: &Deck, asked: &Asked, levels: bool) -> Option<Found> {
    find_all(deck, asked, levels).into_iter().next()
}

/// Where `deck` defines what `asked` asks for; several places for a model
/// name that has one card for each bin (`nch.1`, `nch.2`). `levels`: the
/// levels of `asked` are those of this deck, and a name is looked for
/// from its level outwards; else the name is looked for in every level
/// (another deck, which may hold the definition that this one lacks).
pub fn find_all(deck: &Deck, asked: &Asked, levels: bool) -> Vec<Found> {
    let index = &deck.index;
    let of_def = |def: usize| {
        let d = &index.defs[def];
        Found {
            file: d.file,
            span: d.name,
            def: Some(def),
        }
    };
    let lookup = |kind: DefKind, name: &str, level: Option<usize>| -> Vec<usize> {
        let found = match (levels, level, kind) {
            // (a port is a name of its own subckt only)
            (true, Some(level), DefKind::Port) => index.lookup_here(kind, name, level),
            (true, Some(level), _) => index.lookup(kind, name, level),
            (_, _, DefKind::Port) => None,
            _ => index.lookup_anywhere(kind, name),
        };
        match (found, kind, level) {
            (Some(def), ..) => vec![def],
            (None, DefKind::Model, Some(level)) if levels => index.lookup_bins(name, level),
            _ => Vec::new(),
        }
    };
    let first = |kind: DefKind, name: &str, level: Option<usize>| {
        lookup(kind, name, level).into_iter().next()
    };
    let one = |def: Option<usize>| def.map(of_def).into_iter().collect::<Vec<Found>>();
    match asked {
        Asked::Include(target) => {
            let Some(file) = (*target).filter(|_| levels) else {
                return Vec::new();
            };
            vec![Found {
                file,
                span: Span::new(0, 0, index.base_line(file) + 1),
                def: None,
            }]
        }
        // (an element is not the name of a definition)
        Asked::Element { .. } => Vec::new(),
        Asked::Argument { file, span } if levels => vec![Found {
            file: *file,
            span: *span,
            def: None,
        }],
        Asked::Argument { .. } => Vec::new(),
        Asked::Node { name, level } => one(first(DefKind::Port, name, Some(*level))),
        Asked::CalleeParam {
            name,
            callee,
            level,
            ..
        } => {
            let body = first(DefKind::Subckt, callee, Some(*level))
                .and_then(|subckt| Some(index.defs[subckt].body.as_ref()?.level));
            one(body.and_then(|body| index.lookup_here(DefKind::Param, name, body)))
        }
        Asked::Pin {
            callee, at, level, ..
        } => {
            let port = first(DefKind::Subckt, callee, *level).and_then(|subckt| {
                let body = index.defs[subckt].body.as_ref()?;
                body.ports.get(*at as usize).copied()
            });
            one(port)
        }
        Asked::Name { name, kinds, level } => kinds
            .iter()
            .map(|kind| lookup(*kind, name, *level))
            .find(|defs| !defs.is_empty())
            .unwrap_or_default()
            .into_iter()
            .map(of_def)
            .collect(),
    }
}

/// The places of level `level` of `deck` that name the net `name`: the
/// nodes of its elements and the pins of its `X` lines.
pub fn net_references(deck: &Deck, name: &str, level: usize) -> Vec<Found> {
    let mut found = Vec::new();
    for file in 0..deck.files.len() {
        for site in deck.index.sites(file) {
            if site.level == level
                && matches!(site.kind, SiteKind::Node | SiteKind::Pin { .. })
                && deck.text(file, &site.span).eq_ignore_ascii_case(name)
            {
                found.push(Found {
                    file,
                    span: site.span,
                    def: None,
                });
            }
        }
    }
    found
}

/// The pins of the `X` lines of `deck` that connect the port `port` of the
/// subckt `subckt`
fn pins_of_port(deck: &Deck, subckt: usize, port: usize) -> Vec<Found> {
    let index = &deck.index;
    let Some(at) = index.defs[subckt]
        .body
        .as_ref()
        .and_then(|body| body.ports.iter().position(|p| *p == port))
    else {
        return Vec::new();
    };
    let mut found = Vec::new();
    for file in 0..deck.files.len() {
        for site in index.sites(file) {
            if let SiteKind::Pin { callee, at: pin } = site.kind
                && pin as usize == at
                && index.lookup(DefKind::Subckt, deck.text(file, &callee), site.level)
                    == Some(subckt)
            {
                found.push(Found {
                    file,
                    span: site.span,
                    def: None,
                });
            }
        }
    }
    found
}

/// The most text that [`references`] reads for the places of a parameter
const MAX_SEARCH_BYTES: usize = 64 << 20;

/// The places of `deck` that name the definition `def`: the `X` lines of a
/// subckt, the devices of a model, and for a parameter, a function or a
/// port the words of its name that find it.
pub fn references(deck: &Deck, def: usize) -> Vec<Found> {
    let index = &deck.index;
    let d = &index.defs[def];
    let name = deck.text(d.file, &d.name);
    let mut found = Vec::new();
    // (a model name with bins finds each card of them)
    let names_def = |place: Place| {
        asked(deck, place)
            .is_some_and(|a| find_all(deck, &a, true).iter().any(|f| f.def == Some(def)))
    };
    // the name that a device writes for a card of a bin: `nch` for `nch.1`
    let base = name
        .rsplit_once('.')
        .filter(|(_, bin)| d.kind == DefKind::Model && bin.bytes().all(|b| b.is_ascii_digit()))
        .map_or(name, |(base, _)| base);
    match d.kind {
        DefKind::Subckt | DefKind::Model => {
            for file in 0..deck.files.len() {
                for site in index.sites(file) {
                    let kind_fits = matches!(
                        (site.kind, d.kind),
                        (SiteKind::Callee, DefKind::Subckt)
                            | (SiteKind::Model, _)
                            | (SiteKind::ModelOrValue, DefKind::Model)
                    );
                    let written = deck.text(file, &site.span);
                    if kind_fits
                        && (written.eq_ignore_ascii_case(name)
                            || written.eq_ignore_ascii_case(base))
                        && names_def(Place {
                            file,
                            offset: site.span.start,
                        })
                    {
                        found.push(Found {
                            file,
                            span: site.span,
                            def: None,
                        });
                    }
                }
            }
        }
        // the net of the port in the body of its subckt, and the pins of
        // the `X` lines that connect it
        DefKind::Port => {
            found.extend(net_references(deck, name, d.level));
            if let Some(subckt) = index.levels[d.level].owner {
                found.extend(pins_of_port(deck, subckt, def));
            }
        }
        DefKind::Param | DefKind::Func => {
            let total: usize = deck.files.iter().map(|f| f.text.len()).sum();
            if total > MAX_SEARCH_BYTES {
                return found;
            }
            let lower = name.to_lowercase();
            for (file, f) in deck.files.iter().enumerate() {
                let text = f.text.to_lowercase();
                // (lowercase keeps the offsets of ASCII text; a text that
                // it changes in length is not searched)
                if text.len() != f.text.len() {
                    continue;
                }
                for (at, _) in text.match_indices(&lower) {
                    let whole = word_at(&f.text, at, in_plain_name)
                        .is_some_and(|(s, e)| s == at && e == at + lower.len());
                    let place = Place { file, offset: at };
                    let is_def = file == d.file && at == d.name.start;
                    if whole && !is_def && names_def(place) {
                        found.push(Found {
                            file,
                            span: Span::new(at, at + lower.len(), 1),
                            def: None,
                        });
                    }
                }
            }
        }
    }
    found
}
