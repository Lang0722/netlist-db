//! Queries over HSPICE netlists.
//!
//! [`Netlist::load`] loads a deck once, and the queries read it; they
//! never expand the hierarchy. The work is done by the C++ engine of
//! `cpp/` (`cpp/src/query/`), which this crate compiles and binds: a
//! [`Netlist`] is a deck that the engine loaded, and each query asks the
//! engine and reads its answer.
//!
//! Every query returns `Result<_, QueryError>`. The lists that can have
//! very many items (subckt rows, element lines, instances, the pins on a
//! net, diagnostics) are [`Paged`], and a page holds as many items as its
//! [`Page`] asks for. Every other list of an answer (ports, pins,
//! children, parameters, defaults, functions, overrides, the steps of a
//! chain, caveats) is whole: the crate gives all that the deck holds, and
//! a caller with little room (the MCP server, for an LLM) shortens the
//! answer itself.
//! Names in answers keep the spelling of their first appearance in the
//! deck; instance paths are lowercase.
//!
//! The modules:
//! - `api`: the types of the answers and of the errors;
//! - [`engine`]: the engine through its C header, with each answer as the
//!   JSON text that the engine writes;
//! - `reply`: from that JSON to the types of `api`;
//! - [`editor`]: beside the queries, what an editor needs of a parse (the
//!   language server reads it).

mod api;
pub mod editor;
pub mod engine;
mod reply;

pub use api::{
    BinChoice, BinRange, ChainStep, ChildCall, Conn, ConnectStmt, DEFAULT_LIMIT, DefParasitics,
    DeviceGroup, Diagnostic, DspfFile, DspfPins, ElementBrief, ElementInfo, ElementParams, Hop,
    InstanceRef, Level, LoadError, Loc, ModelCard, ModelParams, NameText, NetInfo, NetTrace,
    NetView, Page, Paged, Parasitics, PinNet, QueryError, Resolved, StepKind, SubcktInfo,
    SubcktRow, SubcktSort, SubcktText, Summary, TraceDir,
};
pub use netlist_db::parser::{DecodedText, SupplyText, decode_text};
pub use netlist_db::{LibOverride, TitleLine};

use reply::{answer, load_error};
use std::path::PathBuf;

/// What [`Netlist::load`] reads.
#[derive(Debug, Clone)]
pub struct LoadOptions {
    /// The top file of the deck.
    pub path: PathBuf,
    /// The definition to use as the root of the instance paths, for a bare
    /// netlist (definitions only). A plain name is the active top-level
    /// definition, else the one active nested definition with that name;
    /// `outer>cell` names a nested definition.
    pub top: Option<String>,
    /// `.lib` section overrides (another corner).
    pub lib_override: Vec<LibOverride>,
    /// How line 1 of the top file is read.
    pub title_line: TitleLine,
}

impl LoadOptions {
    /// The options for the deck `path`: no `top`, no override, and
    /// `TitleLine::Auto`.
    pub fn new(path: impl Into<PathBuf>) -> Self {
        Self {
            path: path.into(),
            top: None,
            lib_override: Vec::new(),
            title_line: TitleLine::Auto,
        }
    }
}

/// A loaded netlist. It owns its data (`Send + Sync`), so one load serves
/// many queries.
#[derive(Debug)]
pub struct Netlist {
    deck: engine::Deck,
}

impl Netlist {
    /// Parses the deck `opts.path` and the files it includes, and builds the
    /// model. Statement errors become diagnostics; only an unreadable top
    /// file or a bad `opts.top` fails.
    pub fn load(opts: &LoadOptions) -> Result<Netlist, LoadError> {
        Self::load_from(opts, None)
    }

    /// As [`Netlist::load`], where `texts` stands for the files: for the
    /// path of a file that is read as a whole (the top file, an include
    /// that is not a `.lib` section) it gives the text to read in place
    /// of the file, or `None` for a file that is read from the disk. An
    /// editor gives the text of its open documents this way, so that the
    /// answers are those of the text on the screen. The top file must
    /// exist on the disk. A `.lib` section and an included DSPF are always
    /// read from the disk.
    pub fn load_with_texts(opts: &LoadOptions, texts: SupplyText) -> Result<Netlist, LoadError> {
        Self::load_from(opts, Some(&texts))
    }

    fn load_from(opts: &LoadOptions, texts: Option<&SupplyText>) -> Result<Netlist, LoadError> {
        match engine::Deck::load(opts, texts) {
            Ok(deck) => Ok(Netlist { deck }),
            Err(json) => Err(load_error(&json)),
        }
    }

    /// The engine's deck of this netlist, for a caller that hands the
    /// answers on as the JSON that the engine writes (the Python binding).
    pub fn engine(&self) -> &engine::Deck {
        &self.deck
    }

    /// An overview: files, definitions, root, `parhier`, diagnostics.
    pub fn summary(&self) -> Summary {
        answer(self.deck.summary()).unwrap_or_else(|e| panic!("{e}"))
    }

    /// The diagnostics of level `level` (all levels for `None`), in this
    /// order: those of the load in document order, then those of the
    /// included DSPF files; then those of the hierarchy analysis: call
    /// cycles (and the note that the deck can have more), then `X` lines
    /// with no visible definition, then `X` lines whose node count is not
    /// the port count of their subckt, then lines with `m` <= 0, then
    /// lines with the name of an earlier line of their definition, each by
    /// definition, then the lines of the forms that HSPICE rejects, then
    /// `hierarchy_too_large` when the analysis stopped; then those of the
    /// `.option sim_dspf` files. Fails only for a bad `page.cursor`.
    pub fn diagnostics(
        &self,
        level: Option<Level>,
        page: &Page,
    ) -> Result<Paged<Diagnostic>, QueryError> {
        answer(self.deck.diagnostics(level.map(Level::name), page))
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
        answer(self.deck.list_subckts(filter, sort.name(), page))
    }

    /// One definition: ports, header defaults, local parameters, devices by
    /// type, the `X` lines by the subckt they call, counts, and a page of
    /// its element lines. `name` is the active top-level definition, else
    /// the one active nested definition with that name; `outer>cell` names
    /// a nested definition.
    pub fn subckt_info(&self, name: &str, page: &Page) -> Result<SubcktInfo, QueryError> {
        answer(self.deck.subckt_info(name, page))
    }

    /// The text of subckt `name` as written, from its `.subckt` line to
    /// its `.ends` line, as a page of lines. The text stops at the line of
    /// its last non-blank byte, so a definition with no `.ends` stops
    /// before the `.end` line.
    pub fn subckt_text(&self, name: &str, page: &Page) -> Result<SubcktText, QueryError> {
        answer(self.deck.subckt_text(name, page))
    }

    /// The `X` lines that call the definition `name` (the rule of
    /// [`Netlist::subckt_info`]) on some instance path from the root, or
    /// in a definition that the root does not reach, as if that definition
    /// were instantiated at the top level (0 copies): the definition that
    /// holds each, its overrides, its `m`, and the instances it makes.
    pub fn instances_of(&self, name: &str, page: &Page) -> Result<Paged<InstanceRef>, QueryError> {
        answer(self.deck.instances_of(name, page))
    }

    /// One element (device or `X` line) by its instance path from the root
    /// (`x1.x2.m3`; any letter case): type, the definition that holds it,
    /// pins and nets, model, the definition an `X` line binds to on this
    /// path, and its parameters as written.
    pub fn element_info(&self, path: &str) -> Result<ElementInfo, QueryError> {
        answer(self.deck.element_info(path))
    }

    /// The value of parameter `name` (any letter case) as seen in the scope
    /// of the instance `scope_path` (`""`: the top level), under
    /// `.option parhier`, with its chain. `temper` is the circuit
    /// temperature. A name with no definition on the path is `NotFound`,
    /// with close names; a value that cannot be computed is `unresolved`
    /// with the reason.
    pub fn resolve_param(&self, scope_path: &str, name: &str) -> Result<Resolved, QueryError> {
        answer(self.deck.resolve_param(scope_path, name))
    }

    /// The parameters of the element at `path` (a device or an `X` line),
    /// each resolved in the scope of the definition that holds it (the
    /// overrides of an `X` line in the scope of the instance it makes,
    /// golden `ovr_scope_local`): the R/C/L value as `r`/`c`/`l` (the
    /// element's own value, times its `scale=`, golden `src_delay_scale`,
    /// `elem_scale_cl`; the `.op` listing prints R/m under an instance with
    /// `m`), the `dc`, function, `ac` and `acphase` of a source, and every
    /// `key=value`. An `X`-line override that a definition above the new
    /// instance beats (GLOBAL, golden `nested_global`) keeps its own value,
    /// with a caveat that gives the value the instance uses.
    ///
    /// R/C/L: the tokens after the nodes are read as HSPICE reads them (a
    /// word is a model only when a `.model` card of that name is visible,
    /// golden `res_model`). TC1/TC2 at a temperature other than TNOM give
    /// a caveat with the temperature-adjusted value that `.op` prints.
    ///
    /// Sources: with no DC value, `dc` is the value of the function at
    /// t=0 (golden `src_fn_nodc`, `src_sin_t0`, `src_delay_scale`, `pwl_*`:
    /// PULSE, EXP, SFFM their first argument, SIN offset + amplitude ×
    /// sin(phase), PWL its value at t=0, AM 0), with a caveat; other
    /// functions are unresolved. With no DC value and no function it is 0.
    /// An AC magnitude with no phase has the phase 0
    /// (`src_ac_default_phase`).
    pub fn resolve_element(&self, path: &str) -> Result<ElementParams, QueryError> {
        answer(self.deck.resolve_element(path))
    }

    /// The `.model` card that the element at `path` (a MOSFET, an R, C or
    /// L line with a model, a diode, a BJT) uses on its instance path, and
    /// its `key=value` items, each as written and evaluated where the card
    /// is defined, with its chain (the first step is the card's item,
    /// `StepKind::ModelParam`). `names` (any letter case) picks the items
    /// of those names, in that order, and a name that the card does not set
    /// gives an item with no value; with no names, all the items, in card
    /// order. The items come in pages.
    ///
    /// The card is the nearest one on the instance path, from the
    /// element's level up: for a MOSFET, an NMOS or PMOS card of the model
    /// name, else the first bin `name.N` whose ranges hold its L and W (W/NF
    /// unless `WNFLAG=0`), as the model selector chooses it (`selection`
    /// gives the size and the ranges). With no card, the answer has
    /// `unresolved` and no items. A path that names no element, or an
    /// element with no model (an `X` line, a source, an R with no model
    /// word), is a bad argument.
    ///
    /// The values are those written on the card. The simulator derives the
    /// values that a transistor uses from them (bin terms with Leff and
    /// Weff, temperature): those are not computed.
    pub fn resolve_model(
        &self,
        path: &str,
        names: &[&str],
        page: &Page,
    ) -> Result<ModelParams, QueryError> {
        answer(self.deck.resolve_model(path, names, page))
    }

    /// The pins on net `net` (any letter case) in the instance `scope_path`
    /// (`""`: the root; in a bare netlist, the top level), with their roles:
    /// device pins by type, and the port names of the definition that each
    /// `X` line binds to on this path. Ground and the `.global` names are
    /// one net at every level: the list holds the pins in this scope only.
    /// An element of a type that the parser does not read makes the answer
    /// `connectivity_incomplete`.
    ///
    /// In a definition with an included DSPF, [`NetView::Logical`] answers
    /// for the logical net of the node (its `*|NET` block): the pins on all
    /// its nodes, without the parasitic R and C. [`NetView::Physical`] lists
    /// the pins on the nodes as written, with the parasitic R and C: all
    /// the nodes of a DSPF net, or one node. `parasitics` comes from the
    /// `*|NET` block of the net (included, or `.option sim_dspf` for this
    /// scope).
    ///
    /// When the scope has no net `net` and `net` holds a `.`, `net` is an
    /// HSPICE full node name below the scope (`x1.xm1.n1`): an instance
    /// path below `scope_path`, a `.`, and a net of that instance. A net
    /// name can hold a `.` too, so each `.` is tried, the last one first:
    /// HSPICE finds `x1.n.1` as net `n.1` of `x1` (golden
    /// `node_dotted_in_subckt`). HSPICE joins the nets that have one full
    /// name into one node (golden `node_dotted_collision`,
    /// `node_dotted_two_splits_a`), which the model does not do: a caveat
    /// names the other nets with the full name of the answer.
    pub fn net_info(
        &self,
        scope_path: &str,
        net: &str,
        view: NetView,
        page: &Page,
    ) -> Result<NetInfo, QueryError> {
        answer(self.deck.net_info(scope_path, net, view.name(), page))
    }

    /// Where net `net` of the instance `scope_path` goes through ports, up
    /// to `depth` steps: `Down` into the instances whose `X` lines have a
    /// pin on it (to the port of that pin), `Up` from a port of the scope to
    /// the net of the parent on that pin, `Both` from every net reached.
    /// Breadth-first, nearest first; each (instance, net) once. Ground and
    /// the `.global` names connect at every level by name, so the trace
    /// does not follow them. At most 100,000 steps: more gives
    /// `truncated`.
    pub fn trace_net(
        &self,
        scope_path: &str,
        net: &str,
        dir: TraceDir,
        depth: u32,
        page: &Page,
    ) -> Result<NetTrace, QueryError> {
        answer(
            self.deck
                .trace_net(scope_path, net, dir.name(), depth, page),
        )
    }
}
