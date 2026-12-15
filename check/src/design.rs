//! The circuit that the checks read: the expanded hierarchy of a netlist,
//! folded.
//!
//! A [`Cell`] is a subckt as one of its instances has it: its nets, its
//! devices with the values of that instance, and its calls of other
//! cells. Two instances with the same lines and the same values are one
//! cell, so a design of a billion devices that repeats its blocks is a few
//! thousand cells. Nothing here names an instance path: a cell stands for
//! all its [`Cell::copies`].
//!
//! The nets of a cell are numbers from 0, and net 0 is ground in every
//! cell. A value gets in and out of a cell through its
//! [`Cell::boundary`] only: its ports, then its `.global` nets (ground is
//! the first of them).
mod build;
mod reads;

/// A cell of a [`Design`]: an index into [`Design::cells`].
pub type CellId = u32;
/// A net of a cell: an index into [`Cell::nets`].
pub type Net = u32;

/// Ground, in every cell.
pub const GROUND: Net = 0;
/// No net: a pin that the line does not have, or a port that is no way
/// into its cell (see [`Cell::boundary`]).
pub const NO_NET: Net = u32::MAX;

/// The places of the pins of a MOSFET in [`Device::pins`].
pub mod mos {
    pub const D: usize = 0;
    pub const G: usize = 1;
    pub const S: usize = 2;
    pub const B: usize = 3;
}

/// N or P type, from the `.model` card of the line.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Polarity {
    N,
    P,
    /// The line sees no card with its model name.
    Unknown,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Kind {
    Mos(Polarity),
    Bjt(Polarity),
    Diode,
    Resistor,
    Capacitor,
    Inductor,
    Vsource,
    Isource,
}

/// An element line that is not an `X` line.
#[derive(Debug, Clone)]
pub struct Device {
    pub name: Box<str>,
    pub kind: Kind,
    /// `d g s b` of a MOSFET, `c b e s` of a BJT, `p n` of a diode, the
    /// two nodes of the others; [`NO_NET`] after them.
    pub pins: [Net; 4],
    /// The model name, lowercase.
    pub model: Option<Box<str>>,
    /// The value of an R, C or L line and the DC value of a source. NaN
    /// when the line gives none, or one that is not a number.
    pub value: f64,
    /// `w` and `l` of a MOSFET, as written (before `.option scale`); NaN
    /// when the line gives none.
    pub w: f64,
    pub l: f64,
}

impl Device {
    /// The two nets that the device conducts DC between: the drain and
    /// the source of a MOSFET, the two nodes of a resistor, an inductor
    /// and a 0 V source. `None` for the other devices.
    pub fn channel(&self) -> Option<[Net; 2]> {
        let [a, b] = self.channel_pins()?;
        Some([self.pins[a], self.pins[b]])
    }

    /// The places of the nets of [`Device::channel`] in [`Device::pins`].
    pub fn channel_pins(&self) -> Option<[usize; 2]> {
        match self.kind {
            Kind::Mos(_) => Some([mos::D, mos::S]),
            Kind::Resistor | Kind::Inductor => Some([0, 1]),
            Kind::Vsource if self.value == 0.0 => Some([0, 1]),
            _ => None,
        }
    }
}

/// An `X` line: an instance of another cell.
#[derive(Debug, Clone)]
pub struct Call {
    pub name: Box<str>,
    pub cell: CellId,
    /// The net of this cell on each net of the boundary of the cell
    /// called, in the order of [`Cell::boundary`].
    pub nets: Vec<Net>,
}

#[derive(Debug, Clone)]
pub struct Cell {
    /// The subckt name; empty for the top level.
    pub name: Box<str>,
    /// The name of each net, as first written.
    pub nets: Vec<Box<str>>,
    pub devices: Vec<Device>,
    pub calls: Vec<Call>,
    /// The nets where a value gets in and out: the net of each port, then
    /// each `.global` net that the cell or a cell below it uses (ground
    /// first). A port on ground or on a `.global` net is [`NO_NET`]: that
    /// net is the same net everywhere, whatever the `X` line connects.
    pub boundary: Vec<Net>,
    /// The `.global` nets of the boundary: the index of each in
    /// [`Design::globals`], and its net.
    pub globals: Vec<(u32, Net)>,
    /// How many instances of the design are this cell.
    pub copies: u64,
    /// An instance of it: the cell above and the place of the call in
    /// [`Cell::calls`] there. `None` for the root, and for a cell with no
    /// instance.
    pub from: Option<(CellId, u32)>,
    /// The devices and the calls on each net
    devices_on: OnNets,
    calls_on: OnNets,
}

/// For each net of a cell, the things on it: indexes into a list of the
/// cell.
#[derive(Debug, Clone, Default)]
struct OnNets {
    /// By net, where its things start in `things`; one more at the end
    starts: Vec<u32>,
    things: Vec<u32>,
}

impl OnNets {
    /// `nets_of` gives the nets of each thing; a thing is once on a net.
    fn new<N: Iterator<Item = Net>>(
        nets: usize,
        things: usize,
        nets_of: impl Fn(usize) -> N,
    ) -> Self {
        // (once on a net, also for a thing with two pins on it)
        let mut pairs: Vec<(Net, u32)> = (0..things)
            .flat_map(|thing| nets_of(thing).map(move |net| (net, thing as u32)))
            .filter(|&(net, _)| net != NO_NET)
            .collect();
        pairs.sort_unstable();
        pairs.dedup();
        let mut starts = vec![0_u32; nets + 1];
        for &(net, _) in &pairs {
            starts[net as usize + 1] += 1;
        }
        for net in 0..nets {
            starts[net + 1] += starts[net];
        }
        OnNets {
            starts,
            things: pairs.into_iter().map(|(_, thing)| thing).collect(),
        }
    }

    fn on(&self, net: Net) -> &[u32] {
        let net = net as usize;
        &self.things[self.starts[net] as usize..self.starts[net + 1] as usize]
    }
}

impl Cell {
    /// The devices with a pin on `net`: indexes into [`Cell::devices`].
    pub fn devices_on(&self, net: Net) -> &[u32] {
        self.devices_on.on(net)
    }

    /// The calls with `net` on their boundary: indexes into
    /// [`Cell::calls`].
    pub fn calls_on(&self, net: Net) -> &[u32] {
        self.calls_on.on(net)
    }

    /// The net named `name`, in any letter case.
    pub fn net_named(&self, name: &str) -> Option<Net> {
        let at = self
            .nets
            .iter()
            .position(|n| n.eq_ignore_ascii_case(name))?;
        Some(at as Net)
    }

    /// Fills [`Cell::devices_on`] and [`Cell::calls_on`], once the
    /// devices and the calls are known.
    fn index(&mut self) {
        let nets = self.nets.len();
        let pins = |device: usize| self.devices[device].pins.into_iter();
        self.devices_on = OnNets::new(nets, self.devices.len(), pins);
        let boundary = |call: usize| self.calls[call].nets.iter().copied();
        self.calls_on = OnNets::new(nets, self.calls.len(), boundary);
    }
}

/// The circuit of a netlist (see the module).
#[derive(Debug, Clone)]
pub struct Design {
    /// A cell comes after the cells that it calls; the root is the last.
    pub cells: Vec<Cell>,
    pub root: CellId,
    /// The names of the `.global` nets, lowercase; the first is ground,
    /// `0`.
    pub globals: Vec<Box<str>>,
    /// What the netlist has that the design leaves out.
    pub notes: Vec<String>,
}

impl Design {
    pub fn cell(&self, id: CellId) -> &Cell {
        &self.cells[id as usize]
    }

    /// The path of an instance of `cell`, as HSPICE names it (`x1.x2`);
    /// empty for the root.
    pub fn path_of(&self, cell: CellId) -> String {
        let mut names = Vec::new();
        let mut at = cell;
        while let Some((above, call)) = self.cell(at).from {
            names.push(&*self.cell(above).calls[call as usize].name);
            at = above;
        }
        names.reverse();
        names.join(".")
    }

    /// Counts the instances of each cell, and notes one of them.
    fn count_copies(&mut self) {
        self.cells[self.root as usize].copies = 1;
        // (a cell is after the cells that it calls)
        for above in (0..self.cells.len()).rev() {
            let copies = self.cells[above].copies;
            for call in 0..self.cells[above].calls.len() {
                let below = self.cells[above].calls[call].cell;
                let below = &mut self.cells[below as usize];
                below.copies = below.copies.saturating_add(copies);
                below.from.get_or_insert((above as CellId, call as u32));
            }
        }
    }
}
