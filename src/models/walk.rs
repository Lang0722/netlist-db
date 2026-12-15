//! The list of every MOSFET with its model: a walk down each instance of the
//! hierarchy, and the public entry points of the selector.

use super::{
    bin_rules::Size,
    error::SelectError,
    path::{
        Descent, PathLevel, below, condition_error, enter, instance_scope, lines, path_defs,
        resolve,
    },
    select::{Selection, Selector},
};
use crate::{
    AST, Subckt,
    ast::Model,
    eval::{Active, FarRead},
    instance::{Instance, InstanceCtx},
};

/// A MOSFET of the circuit, with the model chosen for it. An `X` line with no
/// definition also gets an entry: its `selection` is
/// [`SelectError::NoSubckt`], and `mname` is the subckt name on the line.
#[derive(Debug, Clone)]
pub struct MosfetModel<'a, 's> {
    /// the path of the instance, e.g. `Xinv.Mn` (the subckt instances above
    /// it, then its own name)
    pub path: String,
    pub instance: &'a Instance<'s>,
    /// the model name on the instance line
    pub mname: &'a str,
    pub selection: Result<Selection<'a, 's>, SelectError>,
}

/// Where a walk of the hierarchy starts: the top level, or an instance of a
/// subckt of the top level with its default parameters
pub(crate) struct Start<'q, 'a, 's> {
    /// the active branches of the top level (they hold options too)
    pub(crate) top_branches: &'q [&'a AST<'s>],
    /// the subckt, if the walk starts in one
    pub(crate) def: Option<&'a Subckt<'s>>,
    /// the definition of the level where the walk starts
    pub(crate) ast: &'a AST<'s>,
    /// what the `.if` blocks of that level give
    pub(crate) active: &'q Active<'a, 's>,
    /// the instance path of that level, itself last
    pub(crate) path: &'q [PathLevel<'q, 'a, 's>],
}

impl<'s> AST<'s> {
    /// Whether the netlist only defines things: no instance line at the top
    /// level, also in no branch of an `.if` block
    pub fn is_library(&self) -> bool {
        self.instance.is_empty()
            && self
                .cond
                .iter()
                .flat_map(|block| &block.branches)
                .all(|branch| branch.ast.is_library())
    }

    /// The model HSPICE uses for a MOSFET at the top level whose model name
    /// is `name`, of length `l` and width `w` (in meters) and one finger:
    /// the model named `name`, or the bin `name.N` that holds `l` and `w`
    pub fn select_model(&self, name: &str, l: f64, w: f64) -> Result<&Model<'s>, SelectError> {
        let (scope, active) = self.top_level();
        let mut sel = Selector::new(self, &active.branches);
        let size = Size {
            l,
            w,
            nf: 1.0,
            wnflag: None,
            nfin: 1.0,
            wsheet: 0.0,
        };
        let path = [PathLevel::new(&scope, self, &active)];
        sel.choose(name, size, &path).map(|s| s.model)
    }

    /// Every MOSFET of the circuit, in netlist order: the MOSFETs at the top
    /// level, and in the subckt instances under it. For each one: its
    /// instance path, its length and width (with the parameters of every
    /// subckt instance above it), and the model chosen for it.
    ///
    /// The list holds every transistor; for a circuit with millions of them,
    /// see [`AST::for_each_mosfet_model`] and [`AST::model_usage`].
    pub fn mosfet_models(&self) -> Vec<MosfetModel<'_, 's>> {
        let mut out = Vec::new();
        log_far_reads(&self.for_each_mosfet_model(|m| out.push(m)));
        out
    }

    /// The MOSFETs of the subckt `name` (defined at the top level), as in
    /// [`AST::mosfet_models`], for an instance of it with its default
    /// parameters; e.g. the cells of a library. `None` if there is no such
    /// subckt. The paths start below the subckt (`MM1`, `XI0.MM2`).
    pub fn mosfet_models_of(&self, name: &str) -> Option<Vec<MosfetModel<'_, 's>>> {
        let mut out = Vec::new();
        log_far_reads(&self.for_each_mosfet_model_of(name, |m| out.push(m))?);
        Some(out)
    }

    /// Calls `f` with each MOSFET of [`AST::mosfet_models`], in the same
    /// order, without keeping them: for circuits whose hierarchy holds too
    /// many transistors to list in memory. Returns the reads where HSPICE can use
    /// a different value.
    pub fn for_each_mosfet_model<'a>(&'a self, f: impl FnMut(MosfetModel<'a, 's>)) -> Vec<FarRead> {
        self.walk_from(None, f)
            .expect("the walk of the top level has a start")
    }

    /// [`AST::for_each_mosfet_model`] for the subckt `name`, as in
    /// [`AST::mosfet_models_of`]. `None` if there is no such subckt.
    pub fn for_each_mosfet_model_of<'a>(
        &'a self,
        name: &str,
        f: impl FnMut(MosfetModel<'a, 's>),
    ) -> Option<Vec<FarRead>> {
        self.walk_from(Some(name), f)
    }

    /// The list walk from the top level, or from the subckt `subckt`
    fn walk_from<'a>(
        &'a self,
        subckt: Option<&str>,
        f: impl FnMut(MosfetModel<'a, 's>),
    ) -> Option<Vec<FarRead>> {
        let ((), far_reads) = self.with_start(subckt, |start| {
            let mut walk = Walk {
                sel: Selector::new(self, start.top_branches),
                f,
                descent: Descent::new(start.def),
            };
            walk.level(start.ast, start.active, start.path);
        })?;
        Some(far_reads)
    }

    /// Runs `run` from the top level, or from an instance of its subckt
    /// `subckt` with its default parameters, and returns its result with the
    /// reads where HSPICE can use a different value. `None` if there is no such
    /// subckt.
    pub(crate) fn with_start<'a, R>(
        &'a self,
        subckt: Option<&str>,
        run: impl FnOnce(Start<'_, 'a, 's>) -> R,
    ) -> Option<(R, Vec<FarRead>)> {
        let (scope, top) = self.top_level();
        let top_level = PathLevel::new(&scope, self, &top);
        let result = match subckt {
            None => run(Start {
                top_branches: &top.branches,
                def: None,
                ast: self,
                active: &top,
                path: &[top_level],
            }),
            Some(name) => {
                let def = resolve(name, top_level.defs())?;
                let (child, active) = instance_scope(&scope, def, &[]);
                let path = [top_level, PathLevel::new(&child, &def.ast, &active)];
                run(Start {
                    top_branches: &top.branches,
                    def: Some(def),
                    ast: &def.ast,
                    active: &active,
                    path: &path,
                })
            }
        };
        Some((result, scope.far_reads()))
    }
}

/// Logs the reads where HSPICE can use a different value
pub(super) fn log_far_reads(far_reads: &[FarRead]) {
    for far in far_reads {
        crate::warn!("{far}");
    }
}

/// A walk down the instance hierarchy, calling `f` with each MOSFET
struct Walk<'a, 's, F> {
    sel: Selector<'a, 's>,
    f: F,
    descent: Descent<'a, 's>,
}

impl<'a, 's, F: FnMut(MosfetModel<'a, 's>)> Walk<'a, 's, F> {
    /// The rows of a level: `ast` is its definition, `active` what its `.if`
    /// blocks give for this instance, and `path` its instance path, itself last
    fn level(&mut self, ast: &'a AST<'s>, active: &Active<'a, 's>, path: &[PathLevel<'_, 'a, 's>]) {
        for e in &active.errors {
            self.row(&e.block.line, "", Err(condition_error(e)));
        }
        for inst in lines(ast, &active.branches) {
            self.line(inst, path);
        }
    }

    /// The rows of the line `inst` of the level at the end of `path`
    fn line(&mut self, inst: &'a Instance<'s>, path: &[PathLevel<'_, 'a, 's>]) {
        match &inst.ctx {
            InstanceCtx::MOSFET(m) => {
                let line = self.sel.read_line(m, path_defs(path));
                let selection = self.sel.select_line(line, path);
                self.row(inst, line.name(), selection);
            }
            InstanceCtx::Subckt(x) => match enter(x, path, self.descent.expanding()) {
                Err(e) => self.row(inst, x.cktname, Err(e)),
                Ok(def) => {
                    let scope = path.last().expect("the top level at least").scope;
                    let (child, active) = instance_scope(scope, def, &x.params);
                    let inner = below(path, PathLevel::new(&child, &def.ast, &active));
                    self.descent.enter(inst.name, def);
                    self.level(&def.ast, &active, &inner);
                    self.descent.leave();
                }
            },
            _ => {}
        }
    }

    /// Calls `f` with the row of the line `instance`
    fn row(
        &mut self,
        instance: &'a Instance<'s>,
        mname: &'a str,
        selection: Result<Selection<'a, 's>, SelectError>,
    ) {
        let path = self.descent.path_of(instance.name);
        (self.f)(MosfetModel {
            path,
            instance,
            mname,
            selection,
        });
    }
}
