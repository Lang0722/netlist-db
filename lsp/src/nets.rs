//! The nets of a deck through its cells. A net of a cell goes on below
//! it, in each subckt that an `X` line gives it to as a port, and above
//! it, when it is a port, in each cell with an `X` line of its subckt.
//!
//! The nets are those of the definitions, not of the instance paths: a
//! net of a subckt is one net here, for all its instances. Going down
//! from a net stays on that net (the port of the subckt is the net, in
//! the instance that the `X` line makes). Going up from a port gives the
//! net of each `X` line that calls the subckt: one for each use.
use crate::{
    deck::{Deck, Place},
    index::{DefKind, Site, SiteKind},
    resolve::{Found, Named, named},
};
use netlist_query::editor::Span;
use std::{collections::HashSet, path::Path};

/// The most steps that one answer lists; the rest are counted.
pub const MAX_HOPS: usize = 2000;

/// The most places of a net with what is below it
pub const MAX_PLACES: usize = 20_000;

/// The most nets below a net that [`places_below`] reads
pub const MAX_NETS: usize = 2000;

/// A net of a deck, by its name in lowercase
#[derive(Debug, Clone, PartialEq, Eq, Hash)]
pub enum Net {
    /// A net of one cell: `level` is the level of the cell
    /// ([`crate::index::Index::cell`])
    Local { level: usize, name: String },
    /// One net in every cell that has no port of the name: ground, and
    /// a name of `.global`
    Global { name: String },
}

/// The net that a node named `name` in level `level` is
pub fn net_of(deck: &Deck, name: &str, level: usize) -> Net {
    let index = &deck.index;
    let level = index.cell(level);
    let name = name.to_lowercase();
    let port = index.lookup_here(DefKind::Port, &name, level).is_some();
    if index.is_global(&name) && !port {
        Net::Global { name }
    } else {
        Net::Local { level, name }
    }
}

/// The net that the word at `place` names (a node, or a port in its
/// `.subckt` line), with the word: its name as written and where it is.
pub fn net_at(deck: &Deck, place: Place) -> Option<(Net, String, Found)> {
    let index = &deck.index;
    let (name, level, def) = match named(deck, place)? {
        Named::Net { name, level } => (name, level, None),
        Named::Def(def) if index.defs[def].kind == DefKind::Port => {
            let d = &index.defs[def];
            (deck.text(d.file, &d.name).to_owned(), d.level, Some(def))
        }
        Named::Def(_) => return None,
    };
    // the word under the place: a node of a line, else the port itself
    let site = index
        .site_at(place.file, place.offset)
        .map(|site| site.span);
    let port = def.filter(|def| index.def_at(place.file, place.offset) == Some(*def));
    let word = match (site, port) {
        (Some(span), _) => Found {
            file: place.file,
            span,
            def: None,
        },
        (None, Some(def)) => Found {
            file: index.defs[def].file,
            span: index.defs[def].name,
            def: None,
        },
        (None, None) => Found {
            file: place.file,
            span: Span::new(place.offset, place.offset),
            def: None,
        },
    };
    Some((net_of(deck, &name, level), name, word))
}

/// What the cell of `net` is, for a reader: `in inv`, `at the top level
/// of top.sp`, `global`
pub fn where_text(deck: &Deck, net: &Net) -> String {
    match net {
        Net::Global { .. } => "global net".to_owned(),
        Net::Local { level, .. } if deck.index.levels[*level].owner.is_some() => {
            format!("in {}", cell_name(deck, *level))
        }
        Net::Local { level, .. } => format!("top level of {}", cell_name(deck, *level)),
    }
}

/// The name of the cell of level `level`: its subckt, else its file
pub fn cell_name(deck: &Deck, level: usize) -> String {
    let index = &deck.index;
    match index.levels[index.cell(level)].owner {
        Some(def) => {
            let d = &index.defs[def];
            deck.text(d.file, &d.name).to_owned()
        }
        None => {
            let root = deck.files.iter().find(|file| file.path == deck.root);
            let name = root.and_then(|file| file.path.file_name());
            name.unwrap_or_default().to_string_lossy().into_owned()
        }
    }
}

/// The sites that can name `net`, each with its file: those of the text
/// of its subckt (which is in one file); for a net of a top level and
/// for a global net, those of every file.
fn sites_of<'a>(deck: &'a Deck, net: &Net) -> Box<dyn Iterator<Item = (usize, Site)> + 'a> {
    let index = &deck.index;
    let body = match net {
        Net::Local { level, .. } => index.levels[*level].owner,
        Net::Global { .. } => None,
    };
    let text =
        body.and_then(|def| Some((index.defs[def].file, index.defs[def].body.as_ref()?.text)));
    match text {
        Some((file, text)) => Box::new(
            index
                .sites_in(file, text.start, text.end())
                .map(move |site| (file, site)),
        ),
        None => Box::new(
            (0..deck.files.len())
                .flat_map(move |file| index.sites(file).map(move |site| (file, site))),
        ),
    }
}

/// The places that name `net`: the nodes of the elements and of the `X`
/// lines of its cell (of every cell, for a global net); with `within`,
/// those of that document.
pub fn places(deck: &Deck, net: &Net, within: Option<&Path>) -> Vec<Found> {
    let name = match net {
        Net::Local { name, .. } | Net::Global { name } => name,
    };
    let mut found = Vec::new();
    for (file, site) in sites_of(deck, net) {
        if matches!(site.kind, SiteKind::Node | SiteKind::Pin { .. })
            && within.is_none_or(|path| deck.files[file].path == path)
            && deck.text(file, &site.span).eq_ignore_ascii_case(name)
            && net_of(deck, name, site.level) == *net
        {
            found.push(Found {
                file,
                span: site.span,
                def: None,
            });
        }
    }
    found
}

/// A step of a net through an `X` line
#[derive(Debug, Clone)]
pub struct Hop {
    /// The net on the other side
    pub net: Net,
    /// Its name as written there
    pub name: String,
    /// The name of the `X` line
    pub instance: String,
    /// Down: the subckt that the line calls; up: the cell that holds the
    /// line
    pub cell: String,
    /// Where the other net is named: down, the port in the `.subckt`
    /// line; up, the node of the `X` line
    pub file: usize,
    pub span: Span,
}

/// The steps of an answer, and how many more there are
pub struct Hops {
    pub hops: Vec<Hop>,
    pub more: usize,
}

/// Where `net` goes on below its cell: for each `X` line of the cell
/// with a node on the net, the port of the subckt that the node
/// connects. A global net is the same net in every cell: no step.
pub fn down(deck: &Deck, net: &Net) -> Hops {
    let index = &deck.index;
    let mut found = Hops {
        hops: Vec::new(),
        more: 0,
    };
    let Net::Local { name, .. } = net else {
        return found;
    };
    for (file, site) in sites_of(deck, net) {
        let SiteKind::Pin {
            element,
            callee,
            at,
        } = site.kind
        else {
            continue;
        };
        if !deck.text(file, &site.span).eq_ignore_ascii_case(name)
            || net_of(deck, name, site.level) != *net
        {
            continue;
        }
        let subckt = index.lookup(DefKind::Subckt, deck.text(file, &callee), site.level);
        let port = subckt
            .and_then(|subckt| index.defs[subckt].body.as_ref())
            .and_then(|body| Some((body.level, *body.ports.get(at as usize)?)));
        let Some((body, port)) = port else {
            continue;
        };
        if found.hops.len() == MAX_HOPS {
            found.more += 1;
            continue;
        }
        let port = &index.defs[port];
        let port_name = deck.text(port.file, &port.name);
        found.hops.push(Hop {
            net: net_of(deck, port_name, body),
            name: port_name.to_owned(),
            instance: deck.text(file, &element).to_owned(),
            cell: deck.text(file, &callee).to_owned(),
            file: port.file,
            span: port.name,
        });
    }
    found
}

/// Where `net` comes from above its cell, when it is a port of the
/// subckt: for each `X` line that calls the subckt, the net of the node
/// that the line gives to the port.
pub fn up(deck: &Deck, net: &Net) -> Hops {
    let index = &deck.index;
    let mut found = Hops {
        hops: Vec::new(),
        more: 0,
    };
    let Net::Local { level, name } = net else {
        return found;
    };
    let Some(subckt) = index.levels[*level].owner else {
        return found;
    };
    let ports = index.defs[subckt].body.iter().flat_map(|body| &body.ports);
    let is_port = |port: &&usize| {
        let port = &index.defs[**port];
        deck.text(port.file, &port.name).eq_ignore_ascii_case(name)
    };
    let Some(pin) = ports.clone().position(|port| is_port(&port)) else {
        return found;
    };
    let subckt_name = {
        let d = &index.defs[subckt];
        deck.text(d.file, &d.name)
    };
    for file in 0..deck.files.len() {
        for site in index.sites(file) {
            let SiteKind::Pin {
                element,
                callee,
                at,
            } = site.kind
            else {
                continue;
            };
            if at as usize != pin
                || !deck.text(file, &callee).eq_ignore_ascii_case(subckt_name)
                || index.lookup(DefKind::Subckt, subckt_name, site.level) != Some(subckt)
            {
                continue;
            }
            if found.hops.len() == MAX_HOPS {
                found.more += 1;
                continue;
            }
            let node = deck.text(file, &site.span);
            found.hops.push(Hop {
                net: net_of(deck, node, site.level),
                name: node.to_owned(),
                instance: deck.text(file, &element).to_owned(),
                cell: cell_name(deck, site.level),
                file,
                span: site.span,
            });
        }
    }
    found
}

/// The places of `net` and of what is below it: the net in its cell,
/// then in each subckt that an `X` line gives it to, and so on down. At
/// most [`MAX_PLACES`], of at most [`MAX_NETS`] nets.
pub fn places_below(deck: &Deck, net: &Net) -> Vec<Found> {
    let mut seen: HashSet<Net> = HashSet::from([net.clone()]);
    let mut todo = vec![net.clone()];
    let mut found = Vec::new();
    while let Some(net) = todo.pop() {
        found.extend(places(deck, &net, None));
        if found.len() >= MAX_PLACES {
            found.truncate(MAX_PLACES);
            break;
        }
        for hop in down(deck, &net).hops {
            if seen.len() < MAX_NETS && seen.insert(hop.net.clone()) {
                todo.push(hop.net);
            }
        }
    }
    found
}
