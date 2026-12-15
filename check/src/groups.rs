//! The groups of a design: the devices that channels connect. This is
//! what the topology of a circuit is read from.
//!
//! Two devices are in one group when a path of channels leads from one to
//! the other ([`Device::channel`]: drain to source of a MOSFET, a
//! resistor, an inductor, a 0 V source) with no net on its way that
//! sources set. A supply ends a group, and so does a gate: a gate net is
//! an input of its group. So a group is what switches as one: a logic
//! gate with its stacks, a pass gate with what drives it, a bit line with
//! all its cells.
//!
//! The groups are found on the states of the sources stage
//! ([`crate::volts`]), where each cell knows which of its nets sources
//! set. A cell alone cannot tell what the devices on its ports belong to.
//! So a group with a net on a port is *open*: the cell hands it up to
//! each cell that calls it, where it joins the devices on that net, until
//! no port is left. There the group *closes*, and that state has it.
//!
//! A group is a [`Body`], its devices and nets, seen from a state
//! ([`Group`]). A group that goes up through a cell and meets nothing
//! there keeps its body, so the output stage of a cell is one body,
//! however many nets of the levels above its instances drive.
use crate::{
    design::{Call, Cell, CellId, Design, Device, Kind, NO_NET, Net, mos},
    flow::{Hierarchy, Solved, State},
    volts::{Range, Volts},
};
use rustc_hash::FxHashMap;

/// A group with more devices is not kept: only their number is
/// ([`Body::cut`]). (Most often a supply with no voltage in the rules,
/// which joins all that it feeds.)
pub const LARGEST: usize = 100_000;

/// A net below a state: the calls that lead down to its cell (the place
/// of each in [`Cell::calls`]), and the net there.
#[derive(Debug, Clone, PartialEq, Eq, Hash)]
pub struct Place {
    pub path: Box<[u32]>,
    pub net: Net,
}

impl Place {
    fn here(net: Net) -> Place {
        Place {
            path: Box::default(),
            net,
        }
    }

    /// The same net, from the cell above: `call` leads down to it.
    fn under(&self, call: u32) -> Place {
        Place {
            path: [&[call], &*self.path].concat().into(),
            net: self.net,
        }
    }
}

/// What a net is to a group.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Role {
    /// Sources set it: a supply, or a signal of the rules.
    Rail(Range),
    /// A net of the channels of the group.
    Channel,
    /// Only gates and bulks of the group are on it.
    Input,
}

/// A device of a group.
#[derive(Debug, Clone)]
pub struct Member<'d> {
    /// The calls that lead down to its cell.
    pub path: Box<[u32]>,
    pub device: &'d Device,
    /// The net of each pin: an index into [`Body::nets`], or [`NO_NET`].
    pub pins: [u32; 4],
}

/// The devices and the nets of a group, from the state where the last of
/// them joined it.
#[derive(Debug, Clone)]
pub struct Body<'d> {
    /// The nets that the devices are on. The nets on the boundary of the
    /// cell come first.
    pub nets: Vec<(Place, Role)>,
    pub devices: Vec<Member<'d>>,
    /// How many devices of the group are left out, when it has more than
    /// [`LARGEST`]: then `devices` is empty.
    pub cut: u64,
}

/// A group, from a state.
#[derive(Debug, Clone)]
pub struct Group {
    /// An index into [`Groups::bodies`].
    pub body: u32,
    /// The calls that lead down to the state of the body.
    pub home: Box<[u32]>,
    /// Where the first nets of the body are from this state: those on the
    /// boundary of the cell of the body.
    pub outer: Vec<Place>,
}

impl Group {
    /// Where the net `net` of `body` is from the state of this group.
    pub fn place(&self, body: &Body<'_>, net: u32) -> Place {
        if let Some(place) = self.outer.get(net as usize) {
            return place.clone();
        }
        let (inside, _) = &body.nets[net as usize];
        Place {
            path: [&*self.home, &*inside.path].concat().into(),
            net: inside.net,
        }
    }
}

/// The groups of a design (see the module).
pub struct Groups<'d> {
    pub bodies: Vec<Body<'d>>,
    /// By state of the sources stage: the groups that close there.
    pub closed: Vec<Vec<Group>>,
}

/// The cell that `path` leads down to from `cell`.
pub fn cell_at(design: &Design, cell: CellId, path: &[u32]) -> CellId {
    let down = |cell, &call: &u32| design.cell(cell).calls[call as usize].cell;
    path.iter().fold(cell, down)
}

/// The name of a net or a device `tail` of the cell that `path` leads
/// down to from `cell`, as HSPICE writes it (`x1.x2.tail`).
pub fn name(design: &Design, mut cell: CellId, path: &[u32], tail: &str) -> String {
    let mut name = String::new();
    for &call in path {
        let call = &design.cell(cell).calls[call as usize];
        name.push_str(&call.name);
        name.push('.');
        cell = call.cell;
    }
    name + tail
}

/// For each net of each cell: how many MOSFET gates are on it, in the
/// cell and below it.
pub fn gate_counts(design: &Design) -> Vec<Vec<u64>> {
    let mut counts: Vec<Vec<u64>> = Vec::with_capacity(design.cells.len());
    // (a cell is after the cells that it calls)
    for cell in &design.cells {
        let mut gates = vec![0_u64; cell.nets.len()];
        for device in &cell.devices {
            if let Kind::Mos(_) = device.kind {
                gates[device.pins[mos::G] as usize] += 1;
            }
        }
        for call in &cell.calls {
            let below = &counts[call.cell as usize];
            let boundary = &design.cell(call.cell).boundary;
            for (&inside, &net) in boundary.iter().zip(&call.nets) {
                if inside != NO_NET {
                    gates[net as usize] += below[inside as usize];
                }
            }
        }
        counts.push(gates);
    }
    counts
}

/// The place in the boundary of a net that is not there (see
/// [`ways_out`]).
pub const NO_WAY: u32 = u32::MAX;

/// The groups of the design under `sources`, the sources stage.
pub fn groups<'d>(sources: &Solved<'d, Design, Volts>) -> Groups<'d> {
    let design = sources.under;
    let mut finder = Finder {
        sources,
        ways_out: design.cells.iter().map(ways_out).collect(),
        bodies: Vec::new(),
        open: Vec::new(),
        closed: Vec::new(),
    };
    // (a state is after the states that it calls)
    for state in 0..sources.states.len() as u32 {
        finder.state(state);
    }
    Groups {
        bodies: finder.bodies,
        closed: finder.closed,
    }
}

/// For each net of `cell`: its first place in [`Cell::boundary`], or
/// [`NO_WAY`].
pub fn ways_out(cell: &Cell) -> Vec<u32> {
    let mut ways = vec![NO_WAY; cell.nets.len()];
    for (at, &net) in cell.boundary.iter().enumerate() {
        if net != NO_NET && ways[net as usize] == NO_WAY {
            ways[net as usize] = at as u32;
        }
    }
    ways
}

struct Finder<'s, 'd> {
    sources: &'s Solved<'d, Design, Volts>,
    /// By cell
    ways_out: Vec<Vec<u32>>,
    bodies: Vec<Body<'d>>,
    /// By state: the groups that it hands up, and those that close in it
    open: Vec<Vec<Group>>,
    closed: Vec<Vec<Group>>,
}

impl Finder<'_, '_> {
    /// Finds the groups of the state `at`.
    fn state(&mut self, at: u32) {
        let (mut open, mut closed) = (Vec::new(), Vec::new());
        // (a state that no instance is in has no group)
        if self.sources.states[at as usize].copies > 0 {
            let scene = Scene::new(self.sources, &self.ways_out, at, &self.open, &self.bodies);
            for (root, parts) in scene.parts(&self.open, &self.bodies) {
                let ports = root.and_then(|root| scene.ports.get(&root));
                let group = match (&parts.own[..], &parts.handed[..]) {
                    ([], [(call, group)]) => scene.passed_up(*call, group),
                    _ => {
                        let body = match parts.size > LARGEST {
                            true => Scene::cut(ports, parts.size),
                            false => scene.body(&self.bodies, &parts, root),
                        };
                        let outer = body.nets.iter().map(|(place, _)| place);
                        let outer = outer.take_while(|place| scene.is_outer(place));
                        let outer = outer.cloned().collect();
                        self.bodies.push(body);
                        Group {
                            body: (self.bodies.len() - 1) as u32,
                            home: Box::default(),
                            outer,
                        }
                    }
                };
                match ports {
                    Some(_) => open.push(group),
                    None => closed.push(group),
                }
            }
        }
        self.open.push(open);
        self.closed.push(closed);
    }
}

/// What joins into one group in a state: devices of its cell, and groups
/// that its calls hand up (each with the place of its call).
#[derive(Default)]
struct Parts<'d, 'g> {
    own: Vec<&'d Device>,
    handed: Vec<(u32, &'g Group)>,
    /// How many devices
    size: usize,
}

/// A state whose groups are being found.
struct Scene<'a, 'd> {
    cell: &'d Cell,
    state: &'a State<Volts>,
    /// By cell (see [`ways_out`])
    ways_out: &'a [Vec<u32>],
    /// For each net of the cell: one net of all those that channels join
    /// it to, the same one for each of them
    root_of: Vec<Net>,
    /// By such a net: the nets of the boundary that it stands for. A
    /// group on one of them is open. (None in the root: all close there.)
    ports: FxHashMap<Net, Vec<Net>>,
}

impl<'a, 'd> Scene<'a, 'd> {
    fn new(
        sources: &'a Solved<'d, Design, Volts>,
        ways_out: &'a [Vec<u32>],
        at: u32,
        open: &[Vec<Group>],
        bodies: &[Body<'_>],
    ) -> Self {
        let mut scene = Scene {
            cell: sources.under.cell(sources.cell(at)),
            state: &sources.states[at as usize],
            ways_out,
            root_of: Vec::new(),
            ports: FxHashMap::default(),
        };
        let mut same = Same::new(scene.cell.nets.len());
        for device in &scene.cell.devices {
            if let Some([a, b]) = device.channel()
                && !scene.is_rail(a)
                && !scene.is_rail(b)
            {
                same.join(a, b);
            }
        }
        for (call, &below) in scene.cell.calls.iter().zip(&scene.state.calls) {
            for group in &open[below as usize] {
                let mut nets = scene.nets_here(call, group, &bodies[group.body as usize]);
                let first = nets.next();
                nets.for_each(|net| same.join(first.expect("an earlier net"), net));
            }
        }
        scene.root_of = (0..scene.cell.nets.len() as Net)
            .map(|net| same.find(net))
            .collect();
        if at != sources.root() {
            for &net in &scene.cell.boundary {
                if net != NO_NET && !scene.is_rail(net) {
                    let ports = scene.ports.entry(scene.root_of[net as usize]).or_default();
                    if !ports.contains(&net) {
                        ports.push(net);
                    }
                }
            }
        }
        scene
    }

    fn is_rail(&self, net: Net) -> bool {
        self.state.values[net as usize].set
    }

    /// A net on the boundary of the cell.
    fn is_outer(&self, place: &Place) -> bool {
        let ways_out = &self.ways_out[self.state.node as usize];
        place.path.is_empty() && ways_out[place.net as usize] != NO_WAY
    }

    /// The net of the cell that `place`, of the cell that `call` calls,
    /// is: `None` for a net that is not on the boundary there.
    fn lift(&self, call: &Call, place: &Place) -> Option<Net> {
        let way = match place.path.is_empty() {
            true => self.ways_out[call.cell as usize][place.net as usize],
            false => NO_WAY,
        };
        (way != NO_WAY).then(|| call.nets[way as usize])
    }

    /// The nets of the cell that the channels of `group` are on, a group
    /// that `call` hands up.
    fn nets_here<'b>(
        &'b self,
        call: &'b Call,
        group: &'b Group,
        body: &'b Body<'_>,
    ) -> impl Iterator<Item = Net> + 'b {
        let channels = group.outer.iter().zip(&body.nets);
        let channels = channels.filter(|(_, (_, role))| *role == Role::Channel);
        channels.filter_map(|(place, _)| self.lift(call, place))
    }

    /// What joins into each group of the state, with the net that stands
    /// for the nets of its channels (none: a device between two rails).
    fn parts<'g>(
        &self,
        open: &'g [Vec<Group>],
        bodies: &[Body<'_>],
    ) -> Vec<(Option<Net>, Parts<'d, 'g>)> {
        let mut parts: Vec<(Option<Net>, Parts<'d, 'g>)> = Vec::new();
        let mut at_root: FxHashMap<Net, usize> = FxHashMap::default();
        let mut part_of = |root: Option<Net>, parts: &'_ mut Vec<(Option<Net>, Parts<'d, 'g>)>| {
            let next = parts.len();
            let at = root.map_or(next, |root| *at_root.entry(root).or_insert(next));
            if at == next {
                parts.push((root, Parts::default()));
            }
            at
        };
        for device in &self.cell.devices {
            let Some(ends) = device.channel() else {
                continue;
            };
            let net = ends.into_iter().find(|&net| !self.is_rail(net));
            let at = part_of(net.map(|net| self.root_of[net as usize]), &mut parts);
            let part = &mut parts[at].1;
            part.own.push(device);
            part.size += 1;
        }
        for (place, (call, &below)) in self.cell.calls.iter().zip(&self.state.calls).enumerate() {
            for group in &open[below as usize] {
                let body = &bodies[group.body as usize];
                let net = self.nets_here(call, group, body).next();
                let net = net.expect("an open group has a channel on a port");
                let at = part_of(Some(self.root_of[net as usize]), &mut parts);
                let part = &mut parts[at].1;
                part.handed.push((place as u32, group));
                part.size += body.devices.len() + body.cut as usize;
            }
        }
        parts
    }

    /// The group `group`, which the call at `call` hands up and nothing
    /// joins here, from this state.
    fn passed_up(&self, call: u32, group: &Group) -> Group {
        let line = &self.cell.calls[call as usize];
        let from_here = |place: &Place| match self.lift(line, place) {
            Some(net) => Place::here(net),
            None => place.under(call),
        };
        Group {
            body: group.body,
            home: [&[call], &*group.home].concat().into(),
            outer: group.outer.iter().map(from_here).collect(),
        }
    }

    /// What is kept of a group of `size` devices, too many: its nets
    /// `ports` on the boundary.
    fn cut(ports: Option<&Vec<Net>>, size: usize) -> Body<'d> {
        let ports = ports.into_iter().flatten();
        Body {
            nets: ports
                .map(|&net| (Place::here(net), Role::Channel))
                .collect(),
            devices: Vec::new(),
            cut: size as u64,
        }
    }

    /// The body of the group that `parts` join into; `root` stands for
    /// the nets of its channels.
    fn body(&self, bodies: &[Body<'d>], parts: &Parts<'d, '_>, root: Option<Net>) -> Body<'d> {
        let mut nets: Vec<(Place, Role)> = Vec::new();
        let mut ids: FxHashMap<Place, u32> = FxHashMap::default();
        // the place of a net in `nets`; a net of the channels of one part
        // is one for the group
        let mut id_of = |place: Place, role: Role| {
            let id = *ids.entry(place.clone()).or_insert(nets.len() as u32);
            match nets.get_mut(id as usize) {
                Some((_, known)) if role == Role::Channel => *known = role,
                Some(_) => {}
                None => nets.push((place, role)),
            }
            id
        };
        let role_here = |net: Net| match self.state.values[net as usize] {
            Volts { set: true, range } => Role::Rail(range),
            _ if Some(self.root_of[net as usize]) == root => Role::Channel,
            _ => Role::Input,
        };
        // (a pin that the line does not have stays no net)
        let pin = |net: u32, id_of: &mut dyn FnMut(u32) -> u32| match net {
            NO_NET => NO_NET,
            _ => id_of(net),
        };

        let mut devices = Vec::new();
        for &device in &parts.own {
            let mut own = |net: Net| id_of(Place::here(net), role_here(net));
            devices.push(Member {
                path: Box::default(),
                device,
                pins: device.pins.map(|net| pin(net, &mut own)),
            });
        }
        for &(call, group) in &parts.handed {
            let (body, line) = (
                &bodies[group.body as usize],
                &self.cell.calls[call as usize],
            );
            let here: Vec<u32> = (0..body.nets.len() as u32)
                .map(|net| {
                    let place = group.place(body, net);
                    match self.lift(line, &place) {
                        Some(net) => id_of(Place::here(net), role_here(net)),
                        None => id_of(place.under(call), body.nets[net as usize].1),
                    }
                })
                .collect();
            for member in &body.devices {
                devices.push(Member {
                    path: [&[call], &*group.home, &*member.path].concat().into(),
                    device: member.device,
                    pins: member
                        .pins
                        .map(|net| pin(net, &mut |net| here[net as usize])),
                });
            }
        }

        // the nets on the boundary first
        let mut order: Vec<u32> = (0..nets.len() as u32).collect();
        order.sort_by_key(|&net| !self.is_outer(&nets[net as usize].0));
        let mut moved = vec![0; nets.len()];
        for (new, &old) in order.iter().enumerate() {
            moved[old as usize] = new as u32;
        }
        for member in &mut devices {
            member.pins = member
                .pins
                .map(|net| pin(net, &mut |net| moved[net as usize]));
        }
        let nets = order
            .iter()
            .map(|&old| nets[old as usize].clone())
            .collect();
        Body {
            nets,
            devices,
            cut: 0,
        }
    }
}

/// Which nets are joined: each net leads to one that stands for all.
struct Same(Vec<Net>);

impl Same {
    fn new(nets: usize) -> Same {
        Same((0..nets as Net).collect())
    }

    fn find(&mut self, mut net: Net) -> Net {
        while self.0[net as usize] != net {
            // (each step halves the way for the next call)
            self.0[net as usize] = self.0[self.0[net as usize] as usize];
            net = self.0[net as usize];
        }
        net
    }

    fn join(&mut self, a: Net, b: Net) {
        let (a, b) = (self.find(a), self.find(b));
        self.0[b as usize] = a;
    }
}
