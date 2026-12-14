//! Query engine over HSPICE netlists for LLM tools.
//!
//! [`Netlist::load`] parses a deck once (with `netlist-db`) and lowers the
//! parser's builders into an owned, interned model. The queries read that
//! model; they never expand the hierarchy.
//!
//! Every query returns `Result<_, QueryError>`. The lists of many items
//! (subckt rows, element lines, instances, diagnostics) are [`Paged`].
//! Inside one answer, every other list (ports, pins, children, parameters,
//! defaults, functions, overrides) holds at most [`MAX_LIMIT`] items, and
//! the model names of a device type at most 50, each with its total.
//! The ports of a definition and the pins of an element can be thousands:
//! [`Netlist::subckt_ports`] and [`Netlist::element_pins`] give all of
//! them, in pages.
//! Names in answers keep the spelling of their first appearance in the
//! deck; instance paths are lowercase.
//!
//! The modules, in layers; a module uses only modules of the layers
//! before its own:
//! - the leaves: `api` (the types of the answers), `append_only` (a list
//!   that grows through a shared reference), `intern` (names), `names`
//!   (matching names), `text` (statement text at the byte level), `model`
//!   (the owned model; with the line maps of the texts that left lines
//!   out, and the elements that queries read again from a file after the
//!   load), `show` (how answers write places, texts and definition names),
//!   `netkey` (net keys, and the nets of a definition: ground, the nodes
//!   that `.connect` joins, ports, `.global` names, the net index),
//!   `connect_notes` (the sentences about `.connect`), `defs` (which
//!   definition a name names);
//! - the readings of a line: `rcl` (how an R, C or L line reads),
//!   `rejects` (the load checks of the forms that HSPICE rejects);
//! - the lowering: `lower` (the parser, run on a runtime of its own, and
//!   its builders to the model);
//! - the hierarchy analysis: `hier` (bindings, copies, expanded totals and
//!   its diagnostics, once at load);
//! - path walking: `paths` (an instance path walked as HSPICE names the
//!   instances, the scope it names, its caveats, and the levels that an
//!   included DSPF flattens);
//! - what reads walked paths: `dspf` (the DSPF files from the format to
//!   the answers: the reader of the format, the load of an included file
//!   and of a `.option sim_dspf` one attached to the scope a path names,
//!   the reads of its blocks again on demand, and the net of a node where
//!   `*|NET` blocks and `.connect` meet) and
//!   `other_runs` (the caveats of the `.alter` runs and sweeps);
//! - the load: `load` (the pipeline: lowering, included DSPF files, the
//!   hierarchy analysis, `.option sim_dspf` files);
//! - the queries: `overview` (summary, diagnostics), `subckts` (the
//!   definitions), `element_info` (one element by its path), `params`
//!   (parameter resolution and its queries `resolve_param`,
//!   `resolve_element`, `resolve_model`), `nets` (connectivity:
//!   `net_info`, `trace_net`).

mod api;
mod append_only;
mod connect_notes;
mod defs;
mod dspf;
mod element_info;
mod hier;
mod intern;
mod load;
mod lower;
mod model;
mod names;
mod netkey;
mod nets;
mod other_runs;
mod overview;
mod params;
mod paths;
mod rcl;
mod rejects;
mod show;
mod subckts;
mod text;

pub use api::{
    BinChoice, BinRange, ChainStep, ChildCall, Conn, ConnectStmt, DEFAULT_LIMIT, DefParasitics,
    DeviceGroup, Diagnostic, DspfFile, DspfPins, ElementBrief, ElementInfo, ElementParams,
    ElementPins, Hop, InstanceRef, Level, LoadError, Loc, MAX_LIMIT, ModelCard, ModelParams,
    NameText, NetInfo, NetTrace, NetView, Page, Paged, Parasitics, PinNet, QueryError, Resolved,
    StepKind, SubcktInfo, SubcktPorts, SubcktRow, SubcktSort, SubcktText, Summary, TraceDir,
};
pub use netlist_db::parser::{DecodedText, SupplyText, decode_text};
pub use netlist_db::{LibOverride, TitleLine};

pub(crate) use defs::DefLookup;

use intern::{Interner, Sym};
use model::{Def, DefId, Diag, LocIdx, ParamDef, Parhier, Root, SourceFile};
use std::{collections::HashMap, path::PathBuf};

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
    /// The loaded files, by the parser's `ParsedId`.
    pub(crate) files: Vec<SourceFile>,
    /// The number of distinct files in `files` (by canonical path).
    pub(crate) distinct_files: usize,
    /// The names of the deck, each with the spelling of its first
    /// appearance.
    pub(crate) syms: Interner,
    /// `defs[0]` is the top level ([`model::ROOT`]).
    pub(crate) defs: Vec<Def>,
    /// The active first-run definition of each (scope, name): the scope is
    /// the enclosing definition, [`model::ROOT`] for the top level. A duplicate
    /// is not here; the first definition is.
    pub(crate) def_index: HashMap<(DefId, Sym), DefId>,
    /// The root of the instance paths.
    pub(crate) root: Root,
    /// `.option parhier` of the first run.
    pub(crate) parhier: Parhier,
    /// Every `.option` item, in document order.
    pub(crate) options: Vec<ParamDef>,
    /// The last `.option tnom` with a number at the top level of the first
    /// run. The model selector reads TNOM so (`AST::top_level`).
    pub(crate) tnom: Option<ParamDef>,
    /// The `.global` node names.
    pub(crate) globals: Vec<Sym>,
    /// The first value of each `.temp` line.
    pub(crate) temps: Vec<ParamDef>,
    /// The line of `.alter` block `n` (from 1) is `alters[n - 1]`.
    pub(crate) alters: Vec<LocIdx>,
    /// The diagnostics, in the order of [`Netlist::diagnostics`].
    pub(crate) diags: Vec<Diag>,
    /// The hierarchy analysis (bindings, copies, expanded totals).
    pub(crate) hier: hier::Hier,
    /// The first run has a `.hdl` line (a Verilog-A file, which the loader
    /// does not read): an `X` line can call one of its modules.
    pub(crate) hdl: bool,
    /// The names that the analyses of the first run sweep (`.dc`, a
    /// `sweep` of `.tran`/`.ac`, `.data` blocks they name), sorted by name
    /// (stable: in line order for one name).
    pub(crate) swept: Vec<model::Swept>,
    /// The name index of each definition, built on first use (paths).
    pub(crate) elem_names: std::sync::OnceLock<Vec<std::sync::OnceLock<paths::ElemNames>>>,
    /// The net index of each definition, built on first use (connectivity).
    pub(crate) net_index: std::sync::OnceLock<Vec<std::sync::OnceLock<netkey::NetIndex>>>,
    /// The branches of `.if` blocks that hold `.connect` statements.
    pub(crate) if_branches: Vec<model::IfBranch>,
    /// Whether each of `if_branches` is taken, when the query layer can
    /// tell: computed on first use (see `crate::params`, module `cond`).
    pub(crate) if_taken: std::sync::OnceLock<Vec<Option<bool>>>,
    /// The nets that the `.connect` statements of each definition join,
    /// built on first use (see [`crate::netkey`]).
    pub(crate) connect_unions:
        std::sync::OnceLock<Vec<std::sync::OnceLock<Box<netkey::ConnectUnion>>>>,
    /// An `X` line name holds a `.`: two instances can get one full name
    /// (see [`crate::paths`]). Built on first use.
    pub(crate) dotted_instances: std::sync::OnceLock<bool>,
    /// The DSPF files: included ones, then `.option sim_dspf` ones.
    pub(crate) dspf: Vec<dspf::Dspf>,
    /// The definitions whose netlist is an included DSPF, with its divider.
    pub(crate) flattened: Vec<paths::Flattened>,
    /// The element lines (first run) that a load error skipped: their
    /// definition and name, sorted by definition. Their pins are unknown
    /// (see `crate::nets`).
    pub(crate) skipped: Vec<model::SkippedLine>,
    /// The deck has a `.prot` region, which the loader does not read: a
    /// name can be defined there.
    pub(crate) protected: bool,
    /// The `.option` items that choose the bin of a MOSFET.
    pub(crate) bin_opts: model::BinOptions,
    /// The lines of the `.subckt` statements with no `.ends` (diagnostic
    /// `missing_ends`).
    pub(crate) missing_ends: Vec<LocIdx>,
    /// By definition: the parasitic R and C of the included DSPF files in
    /// it (empty when the deck includes none).
    pub(crate) parasitic_counts: Vec<dspf::RcCounts>,
    /// The parasitic elements that queries read again from the files.
    pub(crate) on_demand: model::OnDemand,
}

impl Netlist {
    /// Parses the deck `opts.path` and the files it includes, and builds the
    /// model. Statement errors become diagnostics; only an unreadable top
    /// file or a bad `opts.top` fails.
    pub fn load(opts: &LoadOptions) -> Result<Netlist, LoadError> {
        load::load(opts, None)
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
        load::load(opts, Some(texts))
    }

    /// A netlist with the names `syms` and nothing else yet: the start of a
    /// load ([`crate::load`] fills it in).
    pub(crate) fn empty(syms: Interner) -> Netlist {
        Netlist {
            files: Vec::new(),
            distinct_files: 0,
            syms,
            defs: Vec::new(),
            def_index: HashMap::new(),
            root: Root::None,
            parhier: Parhier::Global,
            options: Vec::new(),
            tnom: None,
            globals: Vec::new(),
            temps: Vec::new(),
            alters: Vec::new(),
            diags: Vec::new(),
            hier: hier::Hier::default(),
            hdl: false,
            swept: Vec::new(),
            elem_names: Default::default(),
            net_index: Default::default(),
            if_branches: Vec::new(),
            if_taken: Default::default(),
            connect_unions: Default::default(),
            dotted_instances: Default::default(),
            dspf: Vec::new(),
            flattened: Vec::new(),
            skipped: Vec::new(),
            protected: false,
            bin_opts: model::BinOptions::default(),
            missing_ends: Vec::new(),
            parasitic_counts: Vec::new(),
            on_demand: model::OnDemand::default(),
        }
    }

    /// An overview: files, definitions, root, `parhier`, diagnostics.
    pub fn summary(&self) -> Summary {
        overview::summary(self)
    }

    /// The diagnostics of level `level` (all levels for `None`), in this
    /// order: those of the load in document order, then those of the
    /// included DSPF files; then those of the hierarchy analysis (see
    /// `hier::finish`): call cycles (and the note that the deck can have
    /// more), then `X` lines with no visible definition, then `X` lines
    /// whose node count is not the port count of their subckt, then lines
    /// with `m` <= 0, then lines with the name of an earlier line of their
    /// definition, each by definition, then the lines of the forms that
    /// HSPICE rejects (`crate::rejects`), then `hierarchy_too_large` when
    /// the analysis stopped; then those of the `.option sim_dspf` files.
    /// Fails only for a bad `page.cursor`.
    pub fn diagnostics(
        &self,
        level: Option<Level>,
        page: &Page,
    ) -> Result<Paged<Diagnostic>, QueryError> {
        overview::diagnostics(self, level, page)
    }
}
