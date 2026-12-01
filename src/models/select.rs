//! The choice of a model for one MOSFET, with what it computes kept for the
//! next ones: the models of each level by name, the names that expressions
//! read, and the ranges of the bins.

use super::{
    bin_rules::{Limits, Size},
    bins::{LIMITS, limits},
    error::SelectError,
    index::{Bin, ModelIndex},
    line::{MosLine, size},
    options::Options,
    path::{PathLevel, path_defs},
};
use crate::{
    AST,
    ast::{Model, Value},
    eval::{Binding, Scope, expr_names, function_name, lower},
    instance::MOSFET,
    level_order::in_order,
};
use indexmap::IndexSet;
use rustc_hash::{FxHashMap as HashMap, FxHashSet as HashSet};
use std::{ptr, rc::Rc};

/// The model chosen for a MOSFET
#[derive(Debug, Clone)]
pub struct Selection<'a, 's> {
    pub model: &'a Model<'s>,
    /// the length and width it was chosen for (after `.option scale`)
    pub l: f64,
    pub w: f64,
    /// the number of fingers (`NF`, 1 if not given)
    pub nf: f64,
}

/// The functions defined with `.param f(x)=...` anywhere in `ast`
fn function_names(ast: &AST<'_>) -> HashSet<String> {
    let mut names = HashSet::default();
    let mut stack = vec![ast];
    while let Some(a) = stack.pop() {
        names.extend(a.param.iter().filter_map(|kv| function_name(kv.k)));
        names.extend(a.param_func.iter().map(|f| f.name.to_ascii_lowercase()));
        for def in a.subckt.values() {
            names.extend(def.params.iter().filter_map(|kv| function_name(kv.k)));
            stack.push(&def.ast);
        }
        for block in &a.cond {
            stack.extend(block.branches.iter().map(|branch| &branch.ast));
        }
    }
    names
}

/// Chooses models, keeping what that computes: the models of each level by
/// name, and the ranges of the bins
pub(super) struct Selector<'a, 's> {
    opts: Options,
    /// the functions defined with `.param f(x)=...`
    functions: HashSet<String>,
    /// the models of a level (by address)
    index: HashMap<usize, Rc<ModelIndex<'a, 's>>>,
    /// the models of a level with active `.if` branches (by the addresses of
    /// the level and the branches), in netlist order
    merged: HashMap<Vec<usize>, Rc<ModelIndex<'a, 's>>>,
    /// the parameters that an expression reads (`None`: not known)
    names: HashMap<String, Option<Rc<[String]>>>,
    /// the parameters that the ranges of a bin (by address) read
    limit_names: HashMap<usize, Option<Rc<[String]>>>,
    /// the ranges of a bin, for the bindings of the parameters they read
    limits: HashMap<(usize, Vec<Binding>), Result<Limits, SelectError>>,
}

impl<'a, 's> Selector<'a, 's> {
    /// For the netlist `ast`, whose top level has the active branches `active`
    pub(super) fn new(ast: &'a AST<'s>, active: &[&'a AST<'s>]) -> Self {
        Self {
            opts: Options::new(ast, active),
            functions: function_names(ast),
            index: HashMap::default(),
            merged: HashMap::default(),
            names: HashMap::default(),
            limit_names: HashMap::default(),
            limits: HashMap::default(),
        }
    }

    /// The models of the definition `ast`
    pub(super) fn index(&mut self, ast: &'a AST<'s>) -> Rc<ModelIndex<'a, 's>> {
        self.index
            .entry(ptr::from_ref(ast) as usize)
            .or_insert_with(|| Rc::new(ModelIndex::new(&ast.model)))
            .clone()
    }

    /// The models of one level: its definition `ast` with its active branches
    /// `branches`
    fn level_index(
        &mut self,
        ast: &'a AST<'s>,
        branches: &[&'a AST<'s>],
    ) -> Rc<ModelIndex<'a, 's>> {
        if branches.is_empty() {
            return self.index(ast);
        }
        let key: Vec<usize> = std::iter::once(ast)
            .chain(branches.iter().copied())
            .map(|a| ptr::from_ref(a) as usize)
            .collect();
        self.merged
            .entry(key)
            .or_insert_with(|| {
                let models = in_order(ast, branches, &|a| &a.model, &|at| at.model);
                Rc::new(ModelIndex::new(models))
            })
            .clone()
    }

    /// The parameters that the value `v` reads (`None`: not known)
    pub(super) fn names(&mut self, v: &Value<'_>) -> Option<Rc<[String]>> {
        match v {
            Value::Expr(e) => self.text_names(e),
            Value::Num(_) => Some(Rc::from([])),
        }
    }

    /// The parameters that the expression `e` reads (`None`: not known)
    pub(super) fn text_names(&mut self, e: &str) -> Option<Rc<[String]>> {
        if let Some(names) = self.names.get(e) {
            return names.clone();
        }
        let names: Option<Rc<[String]>> = expr_names(e, &self.functions).map(Rc::from);
        self.names.insert(e.to_string(), names.clone());
        names
    }

    /// The parameters that the ranges of the bin `model` read
    pub(super) fn limit_names(&mut self, model: &Model<'_>) -> Option<Rc<[String]>> {
        let addr = ptr::from_ref(model) as usize;
        if let Some(names) = self.limit_names.get(&addr) {
            return names.clone();
        }
        let mut all = IndexSet::new();
        let mut known = true;
        for kv in &model.params {
            if LIMITS.iter().any(|k| kv.k.eq_ignore_ascii_case(k)) {
                match self.names(&kv.v) {
                    Some(names) => all.extend(names.iter().cloned()),
                    None => {
                        known = false;
                        break;
                    }
                }
            }
        }
        let names: Option<Rc<[String]>> = known.then(|| all.into_iter().collect());
        self.limit_names.insert(addr, names.clone());
        names
    }

    /// The ranges of the bin `model`, for a transistor in `scope`
    fn limits(&mut self, model: &Model<'_>, scope: &Scope<'_>) -> Result<Limits, SelectError> {
        let scalm = self.opts.scalm;
        // ranges that call a function are computed each time
        let Some(names) = self.limit_names(model) else {
            return limits(model, scope, scalm);
        };
        let key = (
            ptr::from_ref(model) as usize,
            names.iter().map(|n| scope.binding(n)).collect(),
        );
        self.limits
            .entry(key)
            .or_insert_with(|| limits(model, scope, scalm))
            .clone()
    }

    /// The ranges of `bin`, a bin of a level whose parameters are `scope`. The
    /// ranges of a bin that read no parameter are kept in the bin itself.
    fn bin_limits(&mut self, bin: &Bin<'_, '_>, scope: &Scope<'_>) -> Result<Limits, SelectError> {
        if bin.fixed.get().is_none() {
            let fixed = self
                .limit_names(bin.model)
                .is_some_and(|names| names.is_empty())
                .then(|| limits(bin.model, scope, self.opts.scalm));
            _ = bin.fixed.set(fixed);
        }
        match bin.fixed.get() {
            Some(Some(fixed)) => fixed.clone(),
            _ => self.limits(bin.model, scope),
        }
    }

    /// The model named `name` for a transistor of size `size` on the instance
    /// path `path`. The ranges of a bin are evaluated at the level that defines
    /// it.
    pub(super) fn choose(
        &mut self,
        name: &str,
        size: Size,
        path: &[PathLevel<'_, 'a, 's>],
    ) -> Result<Selection<'a, 's>, SelectError> {
        let Size { l, w, nf, .. } = size;
        // (a bin divides W by a smaller NF, and the circuit has one finger:
        // decks `mx_nf_*`)
        let nf = nf.max(1.0);
        let key = lower(name);
        let key: &str = &key;
        let mut seen = 0;
        for level in path.iter().rev() {
            let index = self.level_index(level.ast, level.branches);
            // a model of this very name
            if let Some(&model) = index.exact.get(key) {
                return Ok(Selection { model, l, w, nf });
            }
            let Some(bins) = index.bins.get(key) else {
                continue;
            };
            if let Some(bin) = bins.iter().find(|bin| !bin.complete) {
                return Err(SelectError::MissingLimits(bin.model.name.to_string()));
            }
            // the first bin that holds the transistor; a bin before it whose
            // ranges cannot be computed makes the choice uncertain: an error
            for bin in bins {
                let limits = self.bin_limits(bin, level.scope)?;
                if limits.hold(&size, self.opts.wnflag) {
                    return Ok(Selection {
                        model: bin.model,
                        l,
                        w,
                        nf,
                    });
                }
            }
            seen += bins.len();
        }
        if seen == 0 {
            return Err(SelectError::NoModel(name.to_owned()));
        }
        Err(SelectError::NoBin {
            name: name.to_owned(),
            l,
            w,
            bins: seen,
        })
    }

    /// How a level whose lines see the definitions `defs` reads the MOSFET line
    /// `m` (see [`MosLine::read`])
    pub(super) fn read_line<'m, 'l>(
        &mut self,
        m: &'m MOSFET<'l>,
        defs: impl Iterator<Item = &'a AST<'s>> + Clone,
    ) -> MosLine<'m, 'l> {
        MosLine::read(m, |word| {
            let key = lower(word);
            defs.clone().any(|ast| self.index(ast).names(&key))
        })
    }

    /// The model of the MOSFET `m`, at the end of the instance path `path`
    pub(super) fn select(
        &mut self,
        m: &MOSFET<'_>,
        path: &[PathLevel<'_, 'a, 's>],
    ) -> Result<Selection<'a, 's>, SelectError> {
        let line = self.read_line(m, path_defs(path));
        self.select_line(line, path)
    }

    /// The model of a MOSFET whose line reads `line`: see [`Selector::select`]
    pub(super) fn select_line(
        &mut self,
        line: MosLine<'_, '_>,
        path: &[PathLevel<'_, 'a, 's>],
    ) -> Result<Selection<'a, 's>, SelectError> {
        let scope = path.last().expect("the top level at least").scope;
        let size = size(line, scope, &self.opts)?;
        let selection = self.choose(line.name(), size, path)?;
        line.check()?;
        Ok(selection)
    }
}
