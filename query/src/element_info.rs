//! [`Netlist::element_info`]: one element by its instance path, as written
//! (type, pins and nets, model, binding, parameters), with the caveats of
//! its path and the nets that `.connect` joins its pins to.
//! [`Netlist::element_pins`]: all its pins, in pages.

use crate::{
    Netlist,
    api::{self, ElementInfo, ElementPins, MAX_LIMIT, NameText, Page, PinNet, QueryError},
    intern::Sym,
    model::{Def, DefId, ElemKind, ElemRef, Element, PinRole, pin_role},
    paths::Walk,
};

/// The model and the parameters of an element as written.
struct Written {
    model: Option<Sym>,
    /// At most [`MAX_LIMIT`].
    params: Vec<NameText>,
    params_total: usize,
    /// Why an R, C or L line has no value, or why HSPICE rejects it.
    caveats: Vec<String>,
}

impl Netlist {
    /// One element (device or `X` line) by its instance path from the root
    /// (`x1.x2.m3`; any letter case): type, the definition that holds it,
    /// pins and nets, model, the definition an `X` line binds to on this
    /// path, and its parameters as written. Of more than [`MAX_LIMIT`] pins
    /// it gives the first ones: [`Netlist::element_pins`] gives them all.
    pub fn element_info(&self, path: &str) -> Result<ElementInfo, QueryError> {
        let mut w = self.walk_element(path)?;
        let Some((def, i)) = w.element() else {
            return Err(QueryError::BadArgument(
                "the path is empty: it names the root, not an element".to_owned(),
            ));
        };
        let e = self.element(def, i);
        let pins_total = self.pins_of(def, i).len();
        // port names only when the node count is the port count, as in
        // `net_info`: else `n1`, `n2`, …
        let port_names = w
            .binding()
            .map(|t| &self.defs[t.idx()])
            .filter(|b| b.ports.len() == pins_total);
        let mut caveats = std::mem::take(&mut w.caveats);
        caveats.extend(self.element_caveats(&w, e, pins_total, port_names.is_some()));
        caveats.extend(self.path_caveats(&w));
        caveats.extend(self.path_alter_caveats(&w));
        let written = self.written(def, i);
        caveats.extend(written.caveats);
        let first: Vec<usize> = (0..pins_total.min(MAX_LIMIT)).collect();
        let pins = self.pin_nets(def, i, port_names, &first);
        caveats.extend(self.pin_connect_caveats(def, i, &first, &pins));
        let binds_to = w.binding().map(|t| self.def_display(t));
        Ok(ElementInfo {
            path: w.path,
            kind: e.kind.name().to_owned(),
            def: self.def_display(def),
            pins,
            pins_total,
            model: written.model.map(|m| self.syms.name(m).to_owned()),
            callee: e.callee.map(|c| self.syms.name(c).to_owned()),
            binds_to,
            params: written.params,
            params_total: written.params_total,
            loc: self.loc(e.loc),
            caveats,
        })
    }

    /// The pins of one element (device or `X` line) by its instance path,
    /// in the order of its line, paged: [`Netlist::element_info`] lists at
    /// most [`MAX_LIMIT`] of them. An `X` line of a subckt with thousands
    /// of ports has that many pins. The caveats are those of the path and
    /// of the pins of the page.
    pub fn element_pins(&self, path: &str, page: &Page) -> Result<ElementPins, QueryError> {
        let mut w = self.walk_element(path)?;
        let Some((def, i)) = w.element() else {
            return Err(QueryError::BadArgument(
                "the path is empty: it names the root, not an element".to_owned(),
            ));
        };
        let e = self.element(def, i);
        let pins_total = self.pins_of(def, i).len();
        // port names as in `element_info`
        let port_names = w
            .binding()
            .map(|t| &self.defs[t.idx()])
            .filter(|b| b.ports.len() == pins_total);
        let places = api::page(0..pins_total, page)?;
        let mut caveats = std::mem::take(&mut w.caveats);
        caveats.extend(self.element_caveats(&w, e, pins_total, port_names.is_some()));
        caveats.extend(self.path_caveats(&w));
        caveats.extend(self.path_alter_caveats(&w));
        let pins = self.pin_nets(def, i, port_names, &places.items);
        caveats.extend(self.pin_connect_caveats(def, i, &places.items, &pins));
        let mut pins = pins.into_iter();
        Ok(ElementPins {
            path: w.path,
            // (one pin for each place, in order)
            pins: places.map(|_| pins.next().expect("a pin for each place")),
            caveats,
        })
    }

    /// The pins at `places` of element `i` of `def` (the first pin is at
    /// place 0) with their roles: the port names of `ports` for an `X`
    /// line, when its node count is the port count. A pin on a node that
    /// `.connect` joins to a node that HSPICE keeps names that net too.
    fn pin_nets(
        &self,
        def: DefId,
        i: ElemRef,
        ports: Option<&Def>,
        places: &[usize],
    ) -> Vec<PinNet> {
        let e = self.element(def, i);
        let nets = self.def_nets(def);
        let nodes = self.pins_of(def, i);
        places
            .iter()
            .map(|&k| PinNet {
                role: match pin_role(e.kind, k) {
                    PinRole::Fixed(name) => name.to_owned(),
                    PinRole::Extra(n) => format!("e{n}"),
                    PinRole::Port(p) => ports
                        .and_then(|b| b.ports.get(p as usize))
                        .map_or_else(|| format!("n{}", p + 1), |&s| self.syms.name(s).to_owned()),
                    PinRole::Node(n) => format!("n{n}"),
                },
                net: self.syms.name(nodes[k]).to_owned(),
                joined_net: nets.moved_to(nodes[k]).map(str::to_owned),
            })
            .collect()
    }

    /// The caveats of the pins `pins` (those at `places`) of element `i` of
    /// `def` that come from `.connect`, as `net_info` gives them for their
    /// nets: the pins that it moves to another net, then for each net of a
    /// pin (in pin order, each once) its statements in `.if` branches and
    /// in `.alter` blocks.
    fn pin_connect_caveats(
        &self,
        def: DefId,
        i: ElemRef,
        places: &[usize],
        pins: &[PinNet],
    ) -> Vec<String> {
        if self.defs[def.idx()].connects.is_empty() {
            return Vec::new();
        }
        let nets = self.def_nets(def);
        let mut out: Vec<String> = self
            .connect_pins_caveat(self.element(def, i), pins)
            .into_iter()
            .collect();
        let nodes = self.pins_of(def, i);
        let mut seen = std::collections::HashSet::new();
        for &k in places {
            let node = nodes[k];
            let key = nets.key(node);
            if !seen.insert(key) {
                continue;
            }
            if let Some(cn) = nets.connected(key) {
                out.extend(self.connect_if_caveat(def, cn));
            }
            out.extend(self.connect_alter_caveats(&nets, key, self.net_key(node)));
        }
        // two nets can name one `.alter` statement
        let mut said = std::collections::HashSet::new();
        out.retain(|c| said.insert(c.clone()));
        out
    }

    /// The caveats of element `e` at the end of the walked path `w`: a type
    /// that the parser does not read, an `X` line with no visible
    /// definition, or one whose node count is not the port count
    /// (`port_names`: it is; `e` has `pins` nodes).
    fn element_caveats(&self, w: &Walk, e: &Element, pins: usize, port_names: bool) -> Vec<String> {
        let mut caveats = Vec::new();
        if let ElemKind::Other(_) = e.kind {
            caveats.push(
                "element type not parsed: its node list and its parameters are not trusted"
                    .to_owned(),
            );
        }
        match (e.kind, w.binding(), e.callee) {
            (ElemKind::Instance, None, Some(callee)) => caveats.push(format!(
                "no definition of subckt `{}` is visible on this path (diagnostic `unresolved_subckt`); its pins are listed as n1, n2, …",
                self.syms.name(callee)
            )),
            (_, Some(t), _) if !port_names => caveats.push(format!(
                "`{}` has {pins} nodes, but subckt `{}` has {} ports: HSPICE rejects the deck (diagnostic `port_count_mismatch`); its pins are listed as n1, n2, …",
                self.syms.name(e.name),
                self.def_display(t),
                self.defs[t.idx()].ports.len()
            )),
            _ => {}
        }
        caveats
    }

    /// The model and parameters of element `i` of `def` as written: for an
    /// R, C or L line, as HSPICE reads the tokens after the nodes.
    fn written(&self, def: DefId, i: ElemRef) -> Written {
        if let Some((model, params, caveats)) = self.rcl_reading(def, i) {
            let params_total = params.len();
            return Written {
                model,
                params: params.into_iter().take(MAX_LIMIT).collect(),
                params_total,
                caveats,
            };
        }
        let e = self.element(def, i);
        let params = self.params_of(def, i);
        Written {
            model: e.model,
            params: params
                .iter()
                .take(MAX_LIMIT)
                .map(|p| self.name_text(p))
                .collect(),
            params_total: params.len(),
            caveats: Vec::new(),
        }
    }
}
