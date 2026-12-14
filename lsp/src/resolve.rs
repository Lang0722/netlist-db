//! From a place in a text to the definition that it names: what the cursor
//! is on ([`asked`]), where a deck defines it ([`find`]), and the places
//! that name a definition ([`references`]).
use crate::{
    deck::{Deck, Place},
    index::{DefKind, SiteKind},
};
use netlist_db::{Span, parser::canonical_cmd};
use std::path::Path;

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
    // (the `+` that starts a continuation line is no operator)
    let before = line[..start].trim_start();
    let before = before.strip_prefix('+').unwrap_or(before);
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
            SiteKind::Pin { callee, at, .. } => Asked::Pin {
                node: name(&site.span),
                callee: name(&callee),
                at,
                level: Some(site.level),
            },
        });
    }
    // No part of the parse holds the place: the word is read by the line.
    let before = place.offset - line_start;
    if line.trim_start().starts_with('*') || before >= comment_start(line) || in_title(deck, place)
    {
        return None;
    }
    // the name of a definition, where it is defined
    if let Some(def) = index.def_at(place.file, place.offset) {
        let def = &index.defs[def];
        return Some(Asked::Name {
            name: deck.text(def.file, &def.name).to_owned(),
            kinds: vec![def.kind],
            level: Some(def.level),
        });
    }
    let file_line = deck.position(place).line + 1;
    if let Some(include) = index.include_at(place.file, file_line) {
        return Some(Asked::Include(include.target));
    }
    if let Some(node) = level.and_then(probed) {
        return Some(node);
    }
    let (start, end) = word_at(text, place.offset, in_wide_name)?;
    let at = start - line_start;
    let node = |level: usize| Asked::Node {
        name: text[start..end].to_owned(),
        level,
    };
    // the names of an expression: the parameters and the functions
    let in_value = || {
        let (start, end) = word_at(text, place.offset, in_plain_name)?;
        Some(Asked::Name {
            name: text[start..end].to_owned(),
            kinds: vec![DefKind::Param, DefKind::Func],
            level,
        })
    };
    let (command, command_end) = command_of(text, line_start);
    if start < command_end {
        return None;
    }
    match words_of(command.as_deref()) {
        Words::Nodes => level.map(node),
        Words::NodesAndValues => {
            let is_key = line[end - line_start..].trim_start().starts_with('=');
            if !is_key && in_expression(line, at) {
                in_value()
            } else {
                level.map(node)
            }
        }
        Words::Subckt => Some(Asked::Name {
            name: text[start..end].to_owned(),
            kinds: vec![DefKind::Subckt],
            level,
        }),
        Words::Outputs => in_expression(line, at).then(in_value).flatten(),
        Words::Values => in_value(),
        Words::Nothing => None,
        // an element line that the parser did not read
        Words::Any if in_expression(line, at) => in_value(),
        Words::Any => Some(Asked::Name {
            name: text[start..end].to_owned(),
            kinds: vec![
                DefKind::Port,
                DefKind::Param,
                DefKind::Func,
                DefKind::Subckt,
                DefKind::Model,
            ],
            level,
        }),
    }
}

/// Where the `$` comment of `line` starts; its length when it has none.
/// A `$` in quotes, and in a word that starts with a letter, is no
/// comment (the rule of the parser: `has_dollar_comment`).
fn comment_start(line: &str) -> usize {
    let mut in_quote = false;
    // whether the word here starts with a letter
    let mut in_name = None;
    for (at, c) in line.char_indices() {
        match c {
            '\'' => in_quote = !in_quote,
            '$' if !in_quote && in_name != Some(true) => return at,
            _ => {}
        }
        in_name = (c.is_alphanumeric() || "_.$".contains(c))
            .then(|| in_name.unwrap_or(c.is_alphabetic() || c == '_'));
    }
    line.len()
}

/// Whether `place` is in the title line of its file (line 1 of a deck,
/// which HSPICE does not read)
fn in_title(deck: &Deck, place: Place) -> bool {
    let title = deck.index.title(place.file);
    title.is_some_and(|line| (line.start..=line.end()).contains(&place.offset))
}

/// The dot command of the statement that holds the line at `line_start`
/// of `text` (in lowercase, its short form written out; `None` for an
/// element line), and where the command word ends when it is on that
/// line (else 0). A `+` line is of the statement of the line that it
/// continues; the blank lines and the comment lines between are passed
/// over.
fn command_of(text: &str, line_start: usize) -> (Option<String>, usize) {
    let line_at = |start: usize| {
        let end = text[start..].find('\n').map_or(text.len(), |n| start + n);
        &text[start..end]
    };
    let continues = |line: &str| {
        let line = line.trim_start();
        line.is_empty() || line.starts_with(['+', '*', '$'])
    };
    let mut start = line_start;
    while start > 0 && continues(line_at(start)) {
        start = text[..start - 1].rfind('\n').map_or(0, |at| at + 1);
    }
    let line = line_at(start);
    let lead = line.len() - line.trim_start().len();
    let Some(word) = line[lead..].strip_prefix('.') else {
        return (None, 0);
    };
    let length = word
        .find(|c: char| !c.is_ascii_alphanumeric())
        .unwrap_or(word.len());
    let command = canonical_cmd(&word[..length].to_ascii_lowercase()).to_owned();
    let end = if start == line_start {
        start + lead + 1 + length
    } else {
        0
    };
    (Some(command), end)
}

/// What the words of a statement are, when the parser keeps no place for
/// them
enum Words {
    /// Nodes: `.global vdd`, `.connect a b`
    Nodes,
    /// Nodes, each with a value: `.ic out=0.9`, `.nodeset v(a)='vdd/2'`
    NodesAndValues,
    /// The name of a subckt: `.ends inv`
    Subckt,
    /// Outputs: only an expression names something (`par('a*2')`)
    Outputs,
    /// Values: `.dc vdd 0 1.8 0.1`, `.temp t`, `.option scale=s`
    Values,
    /// No name of the deck: `.title`, `.end`
    Nothing,
    /// An element line
    Any,
}

fn words_of(command: Option<&str>) -> Words {
    match command {
        None => Words::Any,
        Some("global" | "connect") => Words::Nodes,
        Some("ic" | "nodeset" | "dcvolt") => Words::NodesAndValues,
        Some("ends" | "eom") => Words::Subckt,
        Some("print" | "probe" | "plot" | "graph" | "meas" | "measure") => Words::Outputs,
        Some("title" | "end" | "endl" | "alter" | "protect" | "unprot" | "hdl" | "vec") => {
            Words::Nothing
        }
        Some(_) => Words::Values,
    }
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

/// The most places that [`find_named`] gives
pub const MAX_NAMED: usize = 50;

/// Where `deck` defines the name `name`, for a reader that has no place
/// in the text (an editor that does not give the file to its extensions
/// gives no position in it): the subckts of that name; else its `.model`
/// cards, or the cards of its bins (`name.1`, `name.2`, …) in a level of a
/// file; else its parameters; else its functions. A name can have a
/// definition in each level: all of them are given, in the order of the
/// levels, at most [`MAX_NAMED`], with whether there are more.
pub fn find_named(deck: &Deck, name: &str) -> (Vec<Found>, bool) {
    let index = &deck.index;
    let bins = || -> Vec<usize> {
        let of_files =
            (0..index.levels.len()).filter(|&level| index.levels[level].parent.is_none());
        of_files
            .flat_map(|level| index.lookup_bins(name, level))
            .collect()
    };
    for kind in [
        DefKind::Subckt,
        DefKind::Model,
        DefKind::Param,
        DefKind::Func,
    ] {
        let mut defs: Vec<usize> = index
            .lookup_everywhere(kind, name)
            .take(MAX_NAMED + 1)
            .collect();
        if defs.is_empty() && kind == DefKind::Model {
            defs = bins();
        }
        if !defs.is_empty() {
            let more = defs.len() > MAX_NAMED;
            defs.truncate(MAX_NAMED);
            let found = defs.into_iter().map(|def| Found {
                file: index.defs[def].file,
                span: index.defs[def].name,
                def: Some(def),
            });
            return (found.collect(), more);
        }
    }
    (Vec::new(), false)
}

/// What the uses of a word are asked of
pub enum Named {
    /// A definition
    Def(usize),
    /// A net that is no port of its subckt: its name and its level
    Net { name: String, level: usize },
}

/// What the word at `place` of `deck` names, for its uses: the port of a
/// net that is one, else the net; the definition under the place, or the
/// one that the name there finds.
pub fn named(deck: &Deck, place: Place) -> Option<Named> {
    let asked = asked(deck, place);
    let net = match &asked {
        Some(Asked::Node { name, level }) => Some((name, *level)),
        Some(Asked::Pin {
            node,
            level: Some(level),
            ..
        }) => Some((node, *level)),
        _ => None,
    };
    if let Some((name, level)) = net {
        let node = Asked::Node {
            name: name.clone(),
            level,
        };
        return Some(match find(deck, &node, true).and_then(|found| found.def) {
            Some(port) => Named::Def(port),
            None => Named::Net {
                name: name.clone(),
                level,
            },
        });
    }
    deck.index
        .def_at(place.file, place.offset)
        .or_else(|| find(deck, asked.as_ref()?, true)?.def)
        .map(Named::Def)
}

/// The files of `deck` that a search reads: those of the document
/// `within`, else all of them.
fn files_within<'a>(deck: &'a Deck, within: Option<&'a Path>) -> impl Iterator<Item = usize> + 'a {
    (0..deck.files.len())
        .filter(move |file| within.is_none_or(|path| deck.files[*file].path == path))
}

/// The places of level `level` of `deck` that name the net `name`: the
/// nodes of its elements and the pins of its `X` lines; with `within`,
/// those of that document.
pub fn net_references(deck: &Deck, name: &str, level: usize, within: Option<&Path>) -> Vec<Found> {
    let mut found = Vec::new();
    for file in files_within(deck, within) {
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
fn pins_of_port(deck: &Deck, subckt: usize, port: usize, within: Option<&Path>) -> Vec<Found> {
    let index = &deck.index;
    let Some(at) = index.defs[subckt]
        .body
        .as_ref()
        .and_then(|body| body.ports.iter().position(|p| *p == port))
    else {
        return Vec::new();
    };
    let mut found = Vec::new();
    for file in files_within(deck, within) {
        for site in index.sites(file) {
            if let SiteKind::Pin {
                callee, at: pin, ..
            } = site.kind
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
/// port the words of its name that find it; with `within`, those of
/// that document.
pub fn references(deck: &Deck, def: usize, within: Option<&Path>) -> Vec<Found> {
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
            for file in files_within(deck, within) {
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
            found.extend(net_references(deck, name, d.level, within));
            if let Some(subckt) = index.levels[d.level].owner {
                found.extend(pins_of_port(deck, subckt, def, within));
            }
        }
        DefKind::Param | DefKind::Func => {
            let total: usize = files_within(deck, within)
                .map(|file| deck.files[file].text.len())
                .sum();
            if total > MAX_SEARCH_BYTES {
                return found;
            }
            let lower = name.to_lowercase();
            for file in files_within(deck, within) {
                let f = &deck.files[file];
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
