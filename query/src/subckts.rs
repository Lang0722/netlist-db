//! The subckt queries: the list of definitions with their counts, one
//! definition in detail (with the lists of its statements: ports, defaults,
//! parameters, functions, `.connect` statements; `summary` takes the
//! `.connect` statements of the top level from here), all its ports in
//! pages, its text, and the `X` lines that instantiate it.
//! They read the model and the hierarchy analysis ([`crate::hier`]).

use crate::{
    DefLookup, Netlist,
    api::{
        self, ChildCall, ConnectStmt, DeviceGroup, ElementBrief, InstanceRef, MAX_LIMIT, NameText,
        Page, Paged, QueryError, SubcktInfo, SubcktPorts, SubcktRow, SubcktSort, SubcktText,
    },
    hier::{Copies, NONE, Node},
    intern::Sym,
    model::{Def, DefId, ElemKind, ElemRef, Element, LocIdx},
    names::{glob, suggest},
};
use std::{
    borrow::Cow,
    cmp::Ordering,
    collections::{HashMap, HashSet},
};

/// An iterator whose length is known, for [`api::page`].
struct Known<I> {
    it: I,
    left: usize,
}

impl<I: Iterator> Iterator for Known<I> {
    type Item = I::Item;

    fn next(&mut self) -> Option<I::Item> {
        let item = self.it.next()?;
        self.left = self.left.saturating_sub(1);
        Some(item)
    }

    fn size_hint(&self) -> (usize, Option<usize>) {
        (self.left, Some(self.left))
    }
}

impl<I: Iterator> ExactSizeIterator for Known<I> {}

impl Netlist {
    /// The definition that `name` names (the rule of `find_def`), or a
    /// `NotFound` with close names, or with the qualified names of an
    /// ambiguous nested name.
    fn subckt_by_name(&self, name: &str) -> Result<DefId, QueryError> {
        match self.find_def(name) {
            DefLookup::Found(id) => Ok(id),
            DefLookup::Ambiguous(names) => Err(QueryError::NotFound {
                what: "subckt".to_owned(),
                name: name.to_owned(),
                suggestions: names,
            }),
            DefLookup::NotFound => {
                let wanted = name.trim();
                let plain = !wanted.contains('>');
                let names = (1..self.defs.len())
                    .map(|i| DefId(i as u32))
                    .filter(|&id| self.def_active(id))
                    .map(|id| {
                        let shown = self.def_display(id);
                        let key = if plain {
                            Cow::Borrowed(self.syms.name(self.defs[id.idx()].name))
                        } else {
                            Cow::Owned(shown.clone())
                        };
                        (key, shown)
                    })
                    .collect::<Vec<_>>();
                Err(QueryError::NotFound {
                    what: "subckt".to_owned(),
                    name: name.to_owned(),
                    suggestions: suggest(
                        wanted,
                        names.iter().map(|(k, s)| (k.as_ref(), s.clone())),
                    ),
                })
            }
        }
    }

    /// The note on the copies of definition `id`: why they are `None`, or
    /// a caveat.
    fn copies_note(&self, id: DefId) -> Option<String> {
        let shown = || self.def_display(id);
        match self.hier.def(id).copies {
            Copies::Count(_) => self.defs[id.idx()].first_dup.map(|at| {
                format!(
                    "HSPICE rejects this deck: `{}` is defined again at {}. The counts use this (first) definition",
                    shown(),
                    self.loc_string(at)
                )
            }),
            Copies::Cycle => Some(
                "call cycle: a definition is instantiated inside an instance of itself on an instance path through this one, and HSPICE rejects the deck (diagnostic `subckt_cycle`)"
                    .to_owned(),
            ),
            Copies::Overflow => Some("overflow".to_owned()),
            Copies::NoRoot => Some("no top-level instances".to_owned()),
            Copies::TooLarge => Some("too many lookup contexts".to_owned()),
            Copies::Inactive => {
                let def = &self.defs[id.idx()];
                Some(match def.dup_of {
                    Some(first) => format!(
                        "duplicate definition: HSPICE rejects this deck. Queries use the first definition, at {}",
                        self.loc_string(self.defs[first.idx()].loc)
                    ),
                    None => {
                        let mut at = def.parent;
                        while let Some(p) = at {
                            if self.defs[p.idx()].dup_of.is_some() {
                                break;
                            }
                            at = self.defs[p.idx()].parent;
                        }
                        format!(
                            "inside the duplicate definition `{}`, which queries do not use",
                            at.map_or_else(String::new, |p| self.def_display(p))
                        )
                    }
                })
            }
        }
    }

    /// The `x_lines` of definition `id`; `None` when the analysis stopped
    /// (diagnostic `hierarchy_too_large`).
    fn x_lines(&self, id: DefId) -> Option<usize> {
        (!self.hier.too_large).then(|| self.hier.def(id).x_lines as usize)
    }

    fn subckt_row(&self, id: DefId) -> SubcktRow {
        let def = &self.defs[id.idx()];
        let h = &self.hier.def(id);
        SubcktRow {
            name: self.def_display(id),
            ports: def.ports.len(),
            devices: h.devices as usize,
            x_lines: self.x_lines(id),
            copies: h.copies.count(),
            copies_note: self.copies_note(id),
            loc: self.loc(def.loc),
        }
    }

    /// The `.subckt`/`.macro` definitions of the first run (nested ones
    /// and duplicates included), with their counts. `filter` keeps the
    /// qualified names that contain it (ignoring letter case), or that
    /// match it as a glob when it has `*` or `?`.
    pub fn list_subckts(
        &self,
        filter: Option<&str>,
        sort: SubcktSort,
        page: &Page,
    ) -> Result<Paged<SubcktRow>, QueryError> {
        let filter = filter.map(str::trim).filter(|f| !f.is_empty());
        let lower_filter = filter.map(str::to_ascii_lowercase);
        let mut rows: Vec<(String, DefId)> = (1..self.defs.len())
            .filter(|&i| self.defs[i].alter.is_none())
            .map(|i| {
                let id = DefId(i as u32);
                (self.def_display(id).to_ascii_lowercase(), id)
            })
            .filter(|(key, _)| match (filter, &lower_filter) {
                (Some(f), _) if f.contains(['*', '?']) => glob(f.as_bytes(), key.as_bytes()),
                (_, Some(lf)) => key.contains(lf.as_str()),
                _ => true,
            })
            .collect();
        let h = &self.hier;
        match sort {
            SubcktSort::Name => rows.sort_unstable(),
            SubcktSort::Copies => rows.sort_unstable_by(|a, b| {
                let (ca, cb) = (h.def(a.1).copies.count(), h.def(b.1).copies.count());
                match (ca, cb) {
                    (Some(x), Some(y)) => y.cmp(&x),
                    (Some(_), None) => Ordering::Less,
                    (None, Some(_)) => Ordering::Greater,
                    (None, None) => Ordering::Equal,
                }
                .then_with(|| a.cmp(b))
            }),
            SubcktSort::Devices => rows.sort_unstable_by(|a, b| {
                h.def(b.1)
                    .devices
                    .cmp(&h.def(a.1).devices)
                    .then_with(|| a.cmp(b))
            }),
        }
        Ok(api::page(rows.into_iter(), page)?.map(|(_, id)| self.subckt_row(id)))
    }

    /// One definition: ports, header defaults, local parameters, devices by
    /// type, the `X` lines by the subckt they call, counts, and a page of
    /// its element lines. `name` is the active top-level definition, else
    /// the one active nested definition with that name; `outer>cell` names
    /// a nested definition.
    pub fn subckt_info(&self, name: &str, page: &Page) -> Result<SubcktInfo, QueryError> {
        let id = self.subckt_by_name(name)?;
        let def = &self.defs[id.idx()];
        let first_run: Vec<(usize, &Element)> = def
            .elements
            .iter()
            .enumerate()
            .filter(|(_, e)| e.alter.is_none())
            .collect();
        let elements = api::page(first_run.iter(), page)?.map(|&(i, e)| ElementBrief {
            name: self.syms.name(e.name).to_owned(),
            kind: e.kind.name().to_owned(),
            model: self
                .elem_model(id, ElemRef::Line(i))
                .map(|m| self.syms.name(m).to_owned()),
            callee: e.callee.map(|c| self.syms.name(c).to_owned()),
            loc: self.loc(e.loc),
        });
        let (children, children_total) = self.children(id, def);
        let mut caveats: Vec<String> = self.dup_def_caveat(id).into_iter().collect();
        caveats.extend(self.def_alter_caveats(id));
        // the names of more than one element line of the definition
        let dup_names = self.hier.dup_element_names(id);
        if dup_names > 0 {
            caveats.push(format!(
                "{dup_names} element name{} of `{}` {} more than one line (diagnostic `duplicate_element`): HSPICE rejects the deck when an instance path reaches it. Queries use the first line",
                if dup_names == 1 { "" } else { "s" },
                self.def_display(id),
                if dup_names == 1 { "names" } else { "name" }
            ));
        }
        caveats.extend(self.below_scope_caveats(id));
        let h = &self.hier.def(id);
        let params = || def.params.iter().filter(|p| p.alter.is_none());
        let funcs = || def.funcs.iter().filter(|f| f.alter.is_none());
        Ok(SubcktInfo {
            name: self.def_display(id),
            loc: self.loc(def.loc),
            ports: def
                .ports
                .iter()
                .take(MAX_LIMIT)
                .map(|&p| self.syms.name(p).to_owned())
                .collect(),
            ports_total: def.ports.len(),
            defaults: def
                .defaults
                .iter()
                .take(MAX_LIMIT)
                .map(|p| self.name_text(p))
                .collect(),
            defaults_total: def.defaults.len(),
            params: params()
                .take(MAX_LIMIT)
                .map(|p| self.name_text(p))
                .collect(),
            params_total: params().count(),
            funcs: funcs()
                .take(MAX_LIMIT)
                .map(|f| {
                    let args: Vec<&str> = f.args.iter().map(|&a| self.syms.name(a)).collect();
                    NameText {
                        name: format!("{}({})", self.syms.name(f.name), args.join(",")),
                        text: self.span_text(f.body).into_owned(),
                    }
                })
                .collect(),
            funcs_total: funcs().count(),
            devices_by_type: self.devices_by_type(id, &first_run),
            children,
            children_total,
            x_lines: self.x_lines(id),
            copies: h.copies.count(),
            copies_note: self.copies_note(id),
            caveats,
            elements,
            parasitics: self.def_parasitics(id),
            connects: self.connect_stmts(id),
            connects_total: def.connects.len(),
        })
    }

    /// The ports of one definition, in the order of its `.subckt` line,
    /// paged: [`Netlist::subckt_info`] lists at most [`MAX_LIMIT`] of them,
    /// and the top cell of a chip can have thousands. `name` is read as in
    /// `subckt_info`.
    pub fn subckt_ports(&self, name: &str, page: &Page) -> Result<SubcktPorts, QueryError> {
        let id = self.subckt_by_name(name)?;
        let ports = api::page(self.defs[id.idx()].ports.iter(), page)?;
        let mut caveats: Vec<String> = self.dup_def_caveat(id).into_iter().collect();
        caveats.extend(self.def_alter_caveats(id));
        Ok(SubcktPorts {
            name: self.def_display(id),
            ports: ports.map(|&p| self.syms.name(p).to_owned()),
            caveats,
        })
    }

    /// The `.connect` statements of definition `id`, in document order, at
    /// most [`MAX_LIMIT`] (`summary` lists those of the top level).
    pub(crate) fn connect_stmts(&self, id: DefId) -> Vec<ConnectStmt> {
        self.defs[id.idx()]
            .connects
            .iter()
            .take(MAX_LIMIT)
            .map(|c| ConnectStmt {
                node1: self.syms.name(c.node1).to_owned(),
                node2: self.syms.name(c.node2).to_owned(),
                loc: self.loc(c.loc),
                alter: c.alter,
                in_if: c.in_if(),
            })
            .collect()
    }

    /// The caveat of a definition `id` that is defined again in its scope
    /// (HSPICE rejects the deck).
    fn dup_def_caveat(&self, id: DefId) -> Option<String> {
        self.defs[id.idx()].first_dup.map(|at| {
            format!(
                "HSPICE rejects this deck: `{}` is defined again at {} (golden `dup_subckt`). Queries use this (first) definition",
                self.def_display(id),
                self.loc_string(at)
            )
        })
    }

    /// The text of subckt `name` as written, from its `.subckt` line to
    /// its `.ends` line, as a page of lines. The text stops at the line of
    /// its last non-blank byte, so a definition with no `.ends` stops
    /// before the `.end` line.
    pub fn subckt_text(&self, name: &str, page: &Page) -> Result<SubcktText, QueryError> {
        let id = self.subckt_by_name(name)?;
        let def = &self.defs[id.idx()];
        let source = &self.files[def.text.file as usize];
        let file = &source.text;
        let (from, to) = (def.text.start as usize, def.text.end as usize);
        let start = file[..from].rfind('\n').map_or(0, |n| n + 1);
        let last = from + file[from..to].trim_end().len();
        let end = file[last..].find('\n').map_or(file.len(), |n| last + n);
        let text = &file[start..end];
        let lines = match &source.lines {
            // an included DSPF: the lines of the file, read again
            Some(map) if !map.is_identity() => {
                let last_line = map.file_line(1 + file[..last].matches('\n').count() as u32);
                let total = (last_line + 1).saturating_sub(def.text_line) as usize;
                let idx = api::page(0..total, page)?;
                let read = self.file_lines(def.text.file, def.text_line, &idx.items)?;
                api::Paged {
                    items: read,
                    total: idx.total,
                    next_cursor: idx.next_cursor,
                }
            }
            _ => {
                let total = text.matches('\n').count() + 1;
                let lines = Known {
                    it: text.split('\n').map(|l| l.strip_suffix('\r').unwrap_or(l)),
                    left: total,
                };
                api::page(lines, page)?.map(str::to_owned)
            }
        };
        // `api::page` checked the cursor
        let offset = page
            .cursor
            .as_deref()
            .map_or(0, |c| c.trim().parse::<usize>().unwrap_or(0));
        let mut caveats: Vec<String> = self.dup_def_caveat(id).into_iter().collect();
        caveats.extend(self.def_alter_caveats(id));
        let loc = LocIdx {
            file: def.text.file,
            line: def.text_line,
        };
        if self.missing_ends.contains(&loc) {
            caveats.push(
                "The definition has no `.ends` (diagnostic `missing_ends`): the text goes to the `.end` line or to the end of the file".to_owned(),
            );
        }
        let includes = text
            .split('\n')
            .filter(|l| {
                let l = l.trim_start().as_bytes();
                [&b".inc"[..], b".lib"]
                    .iter()
                    .any(|k| l.len() >= k.len() && l[..k.len()].eq_ignore_ascii_case(k))
            })
            .count();
        if includes > 0 {
            caveats.push(format!(
                "The text has {includes} `.include` or `.lib` line{}: this answer does not show the text of those files. `subckt_info` gives the elements that they add",
                if includes == 1 { "" } else { "s" }
            ));
        }
        Ok(SubcktText {
            name: self.def_display(id),
            loc: self.loc(loc),
            first_line: def
                .text_line
                .saturating_add(u32::try_from(offset).unwrap_or(u32::MAX)),
            lines,
            caveats,
        })
    }

    /// The devices of `elements` by type, most first.
    fn devices_by_type(&self, id: DefId, elements: &[(usize, &Element)]) -> Vec<DeviceGroup> {
        const MAX_MODELS: usize = 50;
        /// The devices of one type.
        struct Group {
            kind: &'static str,
            count: usize,
            /// The models, in the order of their first line.
            models: Vec<Sym>,
            seen: HashSet<Sym>,
        }
        let mut groups: Vec<Group> = Vec::new();
        for &(i, e) in elements
            .iter()
            .filter(|(_, e)| e.kind != ElemKind::Instance)
        {
            let kind = e.kind.name();
            let g = match groups.iter().position(|g| g.kind == kind) {
                Some(g) => g,
                None => {
                    groups.push(Group {
                        kind,
                        count: 0,
                        models: Vec::new(),
                        seen: HashSet::new(),
                    });
                    groups.len() - 1
                }
            };
            let g = &mut groups[g];
            g.count += 1;
            if let Some(m) = self.elem_model(id, ElemRef::Line(i))
                && g.seen.insert(m)
            {
                g.models.push(m);
            }
        }
        groups.sort_by(|a, b| b.count.cmp(&a.count).then(a.kind.cmp(b.kind)));
        groups
            .into_iter()
            .map(|g| DeviceGroup {
                r#type: g.kind.to_owned(),
                count: g.count,
                models: g
                    .models
                    .iter()
                    .take(MAX_MODELS)
                    .map(|&m| self.syms.name(m).to_owned())
                    .collect(),
                models_total: g.seen.len(),
            })
            .collect()
    }

    /// The `X` lines of definition `id` by the subckt name they call, in
    /// the order of the first line (at most [`MAX_LIMIT`]), and the number
    /// of names.
    fn children(&self, id: DefId, def: &Def) -> (Vec<ChildCall>, usize) {
        /// The `X` lines that call one name.
        struct Group {
            callee: Sym,
            x_lines: usize,
            /// The definitions they bind to.
            defs: Vec<DefId>,
            /// One of them has no visible definition in a binding node.
            unresolved: bool,
        }
        let mut groups: Vec<Group> = Vec::new();
        let mut index: HashMap<Sym, usize> = HashMap::new();
        // a stopped analysis left nodes without edges: no bindings then
        let nodes: Vec<&Node> = if self.hier.too_large {
            Vec::new()
        } else {
            self.hier.binding_nodes(id).map(|(_, n)| n).collect()
        };
        let mut line = 0;
        for e in def
            .elements
            .iter()
            .filter(|e| e.alter.is_none() && e.kind == ElemKind::Instance)
        {
            let Some(callee) = e.callee else { continue };
            let g = *index.entry(callee).or_insert_with(|| {
                groups.push(Group {
                    callee,
                    x_lines: 0,
                    defs: Vec::new(),
                    unresolved: false,
                });
                groups.len() - 1
            });
            let g = &mut groups[g];
            g.x_lines += 1;
            for node in &nodes {
                let edge = self.hier.edges_of(node)[line];
                if edge.target == NONE {
                    g.unresolved = true;
                } else {
                    let t = self.hier.node(edge.target).def;
                    if !g.defs.contains(&t) {
                        g.defs.push(t);
                    }
                }
            }
            line += 1;
        }
        let total = groups.len();
        let analysed = !self.hier.too_large;
        let children = groups
            .into_iter()
            .take(MAX_LIMIT)
            .map(|mut g| {
                g.defs.sort_unstable();
                ChildCall {
                    subckt: self.syms.name(g.callee).to_owned(),
                    x_lines: g.x_lines,
                    binds_to: analysed
                        .then(|| g.defs.into_iter().map(|d| self.def_display(d)).collect()),
                    unresolved: analysed.then_some(g.unresolved),
                }
            })
            .collect();
        (children, total)
    }

    /// The `X` lines that call the definition `name` (the rule of
    /// [`Netlist::subckt_info`]) on some instance path from the root, or
    /// in a definition that the root does not reach, as if that definition
    /// were instantiated at the top level (0 copies): the definition that
    /// holds each, its overrides, its `m`, and the instances it makes.
    pub fn instances_of(&self, name: &str, page: &Page) -> Result<Paged<InstanceRef>, QueryError> {
        let id = self.subckt_by_name(name)?;
        if self.hier.too_large {
            return Err(QueryError::BadArgument(
                "the hierarchy was not analysed (diagnostic `hierarchy_too_large`), so the `X` lines of a definition are not known".to_owned(),
            ));
        }
        let mut lines: HashMap<(DefId, u32), Copies> = HashMap::new();
        for (n, node) in self.hier.nodes().iter().enumerate() {
            if !self.hier.binding_node(n as u32) {
                continue;
            }
            for e in self.hier.edges_of(node) {
                if e.target != NONE && self.hier.node(e.target).def == id {
                    lines
                        .entry((node.def, e.elem))
                        .and_modify(|c| *c = c.add(node.copies))
                        .or_insert(node.copies);
                }
            }
        }
        let mut lines: Vec<((DefId, u32), Copies)> = lines.into_iter().collect();
        lines.sort_unstable_by_key(|l| l.0);
        let m = self.syms.get("m");
        // a duplicate `.subckt`: the lines and copies come from the first
        // definition of the called subckt, and of the subckt that holds
        // the line
        let dup_caveat = |d: DefId| {
            format!(
                "HSPICE rejects this deck: subckt `{}` is defined more than once (golden `dup_subckt`). The `X` lines and copies come from its first definition",
                self.def_display(d)
            )
        };
        Ok(
            api::page(lines.into_iter(), page)?.map(|((def, elem), copies)| {
                let d = &self.defs[def.idx()];
                let e = &d.elements[elem as usize];
                let params = d.element_params(e);
                let mut dups = vec![id, def];
                dups.dedup();
                let mut caveats: Vec<String> = dups
                    .into_iter()
                    .filter(|&x| self.defs[x.idx()].first_dup.is_some())
                    .map(dup_caveat)
                    .collect();
                if let Some(text) = m.and_then(|m| self.m_not_positive(d, e, m)) {
                    caveats.push(format!(
                        "`m={text}`: HSPICE rejects an `X` line whose multiplier is zero or less on an instance path (diagnostic `m_not_positive`). The copies still count its instances"
                    ));
                }
                if self.hier.dup_element(def, e.name) {
                    caveats.push(format!(
                        "`{}` names more than one line of `{}` (diagnostic `duplicate_element`): HSPICE rejects the deck when an instance path reaches it",
                        self.syms.name(e.name),
                        self.def_display(def)
                    ));
                }
                caveats.extend(self.def_alter_caveats(def));
                caveats.extend(self.elem_alter_caveats(def, ElemRef::Line(elem as usize)));
                let overrides = || params.iter().filter(|p| Some(p.name) != m);
                InstanceRef {
                    parent: self.def_display(def),
                    instance: self.syms.name(e.name).to_owned(),
                    loc: self.loc(e.loc),
                    overrides: overrides()
                        .take(MAX_LIMIT)
                        .map(|p| self.name_text(p))
                        .collect(),
                    overrides_total: overrides().count(),
                    m: params
                        .iter()
                        .find(|p| Some(p.name) == m)
                        .map(|p| self.param_shown(p)),
                    copies: copies.count(),
                    caveats,
                }
            }),
        )
    }
}
