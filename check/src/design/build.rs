//! The design of a netlist: a walk of its expanded hierarchy
//! ([`netlist_db::expand`]) that goes into an instance only when no
//! instance before it had the same definition, the same definitions in
//! sight, and the same value for each parameter that it reads.
use super::{
    Call, Cell, CellId, Design, Device, GROUND, Kind, NO_NET, Net, Polarity,
    reads::{Names, Reads},
};
use netlist_db::{
    AST, Subckt,
    ast::{KeyValue, ModelType, Value},
    eval::Scope,
    expand::{Level, Visitor},
    instance::{Instance, InstanceCtx},
};
use rustc_hash::FxHashMap;

/// The names that HSPICE reads as ground, in any letter case.
const GROUND_NAMES: [&str; 4] = ["0", "gnd", "gnd!", "ground"];

/// What makes two instances one cell: the definition, the definitions
/// above it that its lines can see a subckt or a model in, and the value
/// of each parameter that it reads (the bits of the number; all the
/// errors are one value).
type Key<'s> = (*const Subckt<'s>, Vec<*const Subckt<'s>>, Vec<u64>);

/// The value of a parameter with no value, in a [`Key`]
const NO_VALUE: u64 = u64::MAX;

impl Design {
    /// The design of the netlist `ast`, from its top level, or from an
    /// instance of its subckt `top` with its default parameters. `None`
    /// when there is no such subckt.
    pub fn build(ast: &AST<'_>, top: Option<&str>) -> Option<Design> {
        let mut globals: FxHashMap<String, u32> = FxHashMap::default();
        globals.insert("0".to_owned(), 0);
        for name in &ast.global {
            let next = globals.len() as u32;
            globals.entry(name.to_lowercase()).or_insert(next);
        }
        let mut names = vec![Box::<str>::default(); globals.len()];
        for (name, at) in &globals {
            names[*at as usize] = name.as_str().into();
        }
        let mut builder = Builder {
            design: Design {
                cells: Vec::new(),
                root: 0,
                globals: names,
                notes: Vec::new(),
            },
            globals,
            open: Vec::new(),
            cells: FxHashMap::default(),
            reads: Reads::new(ast),
            in_sight: Vec::new(),
            unread: 0,
        };
        ast.expand(top, &mut builder)?;
        Some(builder.finish())
    }
}

/// A cell whose lines the walk is reading.
struct Open<'s> {
    cell: Cell,
    /// The net of each node name, lowercase
    nets: FxHashMap<String, Net>,
    /// The node that stands for a node, by `.connect`
    joined: FxHashMap<String, String>,
    /// What makes it a cell, when other instances can be the same cell
    key: Option<Key<'s>>,
    /// Its `X` line in the cell above: the name, and the net on each port
    line: Option<(Box<str>, Vec<Net>)>,
    /// Its definition is in `Builder::in_sight`
    in_sight: bool,
}

struct Builder<'a, 's> {
    design: Design,
    /// The index of each `.global` name in `Design::globals`
    globals: FxHashMap<String, u32>,
    /// The cells that the walk is in, the root first
    open: Vec<Open<'s>>,
    cells: FxHashMap<Key<'s>, CellId>,
    reads: Reads<'a, 's>,
    /// The definitions of `open` that hold a subckt or a model: a line
    /// below them can see it
    in_sight: Vec<*const Subckt<'s>>,
    /// The lines that are left out
    unread: usize,
}

impl<'a, 's> Builder<'a, 's> {
    fn finish(mut self) -> Design {
        let root = self.open.pop().expect("the walk started");
        self.design.root = self.close(root.cell);
        if self.unread > 0 {
            self.design.notes.push(format!(
                "{} lines are left out: `X` lines with no subckt to enter, and element types \
                 that the checks do not read (E, F, G, H, K and others)",
                self.unread
            ));
        }
        self.design.count_copies();
        self.design
    }

    /// The net of the node `name` in the cell that the walk is in.
    fn net(&mut self, name: &str) -> Net {
        let open = self.open.last_mut().expect("the root at least");
        let mut key = name.to_lowercase();
        if let Some(kept) = open.joined.get(&key) {
            key.clone_from(kept);
        }
        if GROUND_NAMES.contains(&key.as_str()) {
            return GROUND;
        }
        if let Some(&net) = open.nets.get(&key) {
            return net;
        }
        let net = open.cell.nets.len() as Net;
        open.cell.nets.push(name.into());
        if let Some(&global) = self.globals.get(&key) {
            open.cell.globals.push((global, net));
        }
        open.nets.insert(key, net);
        net
    }

    /// Starts the cell of an instance `level` of `def` (`None`: the top
    /// level).
    fn open(&mut self, def: Option<&'a Subckt<'s>>, level: &Level<'_, 'a, 's>) -> &mut Open<'s> {
        let mut joined = FxHashMap::default();
        for connect in level.statements().flat_map(|ast| &ast.connect) {
            // (`node1` replaces `node2`)
            let kept = connect.node1.to_lowercase();
            let kept = joined.get(&kept).cloned().unwrap_or(kept);
            joined.insert(connect.node2.to_lowercase(), kept);
        }
        self.open.push(Open {
            cell: Cell {
                name: def.map_or("", |d| d.name).into(),
                nets: vec!["0".into()],
                devices: Vec::new(),
                calls: Vec::new(),
                boundary: Vec::new(),
                globals: vec![(0, GROUND)],
                copies: 0,
                from: None,
                devices_on: Default::default(),
                calls_on: Default::default(),
            },
            nets: FxHashMap::default(),
            joined,
            key: None,
            line: None,
            in_sight: false,
        });
        let ports: Vec<Net> = def
            .iter()
            .flat_map(|d| &d.ports)
            .map(|port| self.net(port))
            .collect();
        let open = self.open.last_mut().expect("pushed above");
        open.cell.boundary = ports;
        open
    }

    /// Ends `cell`: it is a cell of the design from here on.
    fn close(&mut self, mut cell: Cell) -> CellId {
        // (a port on ground or on a `.global` net is no way in)
        let global = |net: Net| cell.globals.iter().any(|&(_, g)| g == net);
        let ports: Vec<Net> = cell
            .boundary
            .iter()
            .map(|&p| if global(p) { NO_NET } else { p })
            .collect();
        cell.boundary = ports;
        cell.boundary
            .extend(cell.globals.iter().map(|&(_, net)| net));
        cell.index();
        self.design.cells.push(cell);
        (self.design.cells.len() - 1) as CellId
    }

    /// Adds the `X` line `name`, with the nets `ports` on the ports of
    /// `cell`, to the cell that the walk is in.
    fn call(&mut self, name: Box<str>, cell: CellId, ports: Vec<Net>) {
        let mut nets = ports;
        // (a `.global` net of the cell called is that net here too)
        let below = self.design.cells[cell as usize].globals.clone();
        for (global, _) in below {
            let name = self.design.globals[global as usize].clone();
            nets.push(self.net(&name));
        }
        let open = self.open.last_mut().expect("the root at least");
        open.cell.calls.push(Call { name, cell, nets });
    }

    /// What makes the instance `inside` of `def` a cell (see [`Key`]).
    fn key(&mut self, def: &'a Subckt<'s>, inside: &Level<'_, 'a, 's>) -> Option<Key<'s>> {
        let names: Names = self.reads.of(def);
        let scope = inside.scope();
        let values = names?
            .iter()
            .map(|name| scope.get(name).map_or(NO_VALUE, f64::to_bits))
            .collect();
        Some((def, self.in_sight.clone(), values))
    }

    fn device(&mut self, name: &str, kind: Kind, nodes: &[&str]) -> &mut Device {
        let mut pins = [NO_NET; 4];
        for (pin, node) in pins.iter_mut().zip(nodes) {
            *pin = self.net(node);
        }
        let devices = &mut self
            .open
            .last_mut()
            .expect("the root at least")
            .cell
            .devices;
        devices.push(Device {
            name: name.into(),
            kind,
            pins,
            model: None,
            value: f64::NAN,
            w: f64::NAN,
            l: f64::NAN,
        });
        devices.last_mut().expect("pushed above")
    }
}

/// The value of `value` in `scope`; NaN when it has none.
fn number(scope: &Scope<'_>, value: &Value<'_>) -> f64 {
    scope.eval(value).unwrap_or(f64::NAN)
}

/// The value of the parameter `name` of a line with the numbers
/// `positional` after its model name and the parameters `params`: a
/// parameter wins over a number.
fn param<'l, 's: 'l>(
    scope: &Scope<'_>,
    name: &str,
    mut positional: impl Iterator<Item = (&'static str, &'l Value<'s>)>,
    params: &'l [KeyValue<'s>],
) -> f64 {
    let keyed = params
        .iter()
        .rev()
        .find(|kv| kv.k.eq_ignore_ascii_case(name));
    let found = match keyed {
        Some(kv) => Some(&kv.v),
        None => positional
            .find(|(key, _)| *key == name)
            .map(|(_, value)| value),
    };
    found.map_or(f64::NAN, |value| number(scope, value))
}

/// The type of the card that a line with the model name `model` sees: the
/// nearest card with that name, or with that name and a bin (`nch.3`).
fn polarity(level: &Level<'_, '_, '_>, model: &str) -> Polarity {
    let named = |card: &str| {
        let bin = card.len() > model.len() && card.as_bytes()[model.len()] == b'.';
        let name = card.get(..model.len()).unwrap_or(card);
        name.eq_ignore_ascii_case(model) && (card.len() == model.len() || bin)
    };
    match level
        .models()
        .find(|card| named(card.name))
        .map(|card| &card.model_type)
    {
        Some(ModelType::NMOS | ModelType::NPN) => Polarity::N,
        Some(ModelType::PMOS | ModelType::PNP) => Polarity::P,
        _ => Polarity::Unknown,
    }
}

impl<'a, 's> Visitor<'a, 's> for Builder<'a, 's> {
    fn start(&mut self, def: Option<&'a Subckt<'s>>, level: &Level<'_, 'a, 's>) {
        self.open(def, level);
    }

    fn line(&mut self, line: &'a Instance<'s>, level: &Level<'_, 'a, 's>) {
        let scope = level.scope();
        match &line.ctx {
            InstanceCtx::Resistor(r) | InstanceCtx::Capacitor(r) | InstanceCtx::Inductor(r) => {
                let (kind, key) = match &line.ctx {
                    InstanceCtx::Resistor(_) => (Kind::Resistor, "r"),
                    InstanceCtx::Capacitor(_) => (Kind::Capacitor, "c"),
                    _ => (Kind::Inductor, "l"),
                };
                // (a `r=` after the value wins)
                let keyed = param(scope, key, std::iter::empty(), &r.params);
                let value = r.value.as_ref().map_or(f64::NAN, |v| number(scope, v));
                let device = self.device(line.name, kind, &[r.n1, r.n2]);
                device.model = r.model.map(|m| m.to_lowercase().into());
                device.value = if keyed.is_nan() { value } else { keyed };
            }
            InstanceCtx::Voltage(v) => {
                // (no DC value and no function: 0)
                let dc = match (&v.source.dc, &v.source.func) {
                    (Some((_, dc)), _) => number(scope, dc),
                    (None, None) => 0.0,
                    (None, Some(_)) => f64::NAN,
                };
                self.device(line.name, Kind::Vsource, &[v.n1, v.n2]).value = dc;
            }
            InstanceCtx::Current(i) => {
                self.device(line.name, Kind::Isource, &[i.n1, i.n2]);
            }
            InstanceCtx::MOSFET(m) => {
                let kind = Kind::Mos(polarity(level, m.mname));
                let size = |name| param(scope, name, m.positional_params(), &m.params);
                let (w, l) = (size("w"), size("l"));
                let nodes = [Some(m.nd), Some(m.ng), Some(m.ns), m.nb];
                let nodes: Vec<&str> = nodes.into_iter().flatten().collect();
                let device = self.device(line.name, kind, &nodes);
                device.model = Some(m.mname.to_lowercase().into());
                (device.w, device.l) = (w, l);
            }
            InstanceCtx::BJT(q) => {
                let kind = Kind::Bjt(polarity(level, q.mname));
                let nodes = [Some(q.nc), Some(q.nb), Some(q.ne), q.ns];
                let nodes: Vec<&str> = nodes.into_iter().flatten().collect();
                self.device(line.name, kind, &nodes).model = Some(q.mname.to_lowercase().into());
            }
            InstanceCtx::Diode(d) => {
                let device = self.device(line.name, Kind::Diode, &[d.nplus, d.nminus]);
                device.model = Some(d.mname.to_lowercase().into());
            }
            _ => self.unread += 1,
        }
    }

    fn enter(
        &mut self,
        line: &'a Instance<'s>,
        def: &'a Subckt<'s>,
        inside: &Level<'_, 'a, 's>,
    ) -> bool {
        let InstanceCtx::Subckt(x) = &line.ctx else {
            unreachable!("the walk enters `X` lines only");
        };
        let ports: Vec<Net> = x.nodes.iter().map(|node| self.net(node)).collect();
        let key = self.key(def, inside);
        if let Some(&cell) = key.as_ref().and_then(|key| self.cells.get(key)) {
            self.call(line.name.into(), cell, ports);
            return false;
        }
        let in_sight = !def.ast.subckt.is_empty() || !def.ast.model.is_empty();
        let open = self.open(Some(def), inside);
        open.key = key;
        open.line = Some((line.name.into(), ports));
        open.in_sight = in_sight;
        if in_sight {
            self.in_sight.push(def);
        }
        true
    }

    fn leave(&mut self) {
        let open = self.open.pop().expect("the walk entered it");
        if open.in_sight {
            self.in_sight.pop();
        }
        let cell = self.close(open.cell);
        if let Some(key) = open.key {
            self.cells.insert(key, cell);
        }
        let (name, ports) = open.line.expect("an `X` line entered it");
        self.call(name, cell, ports);
    }
}
