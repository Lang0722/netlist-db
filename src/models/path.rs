//! The instance path of a level: its levels with their parameters and the
//! definitions their lines see, the subckt that an `X` line enters, and the
//! names of the instances above. The list walk and the summary walk both go
//! down the hierarchy with these.

use super::error::SelectError;
use crate::{
    AST, Subckt,
    ast::KeyValue,
    eval::{Active, CondError, Identity, Scope},
    hierarchy::MAX_HIERARCHY_DEPTH,
    instance::{self, Instance},
    level_order::in_order,
};
use std::{iter::once, ptr};

/// One level of an instance path: the top level, or a subckt instance
#[derive(Clone, Copy)]
pub(crate) struct PathLevel<'q, 'a, 's> {
    /// its parameters
    pub(crate) scope: &'q Scope<'q>,
    /// its definition
    pub(crate) ast: &'a AST<'s>,
    /// the active branches of its `.if` blocks, in netlist order
    pub(crate) branches: &'q [&'a AST<'s>],
}

impl<'q, 'a, 's> PathLevel<'q, 'a, 's> {
    /// The level of the instance `scope` of `ast`, whose `.if` blocks give `active`
    pub(crate) fn new(scope: &'q Scope<'q>, ast: &'a AST<'s>, active: &'q Active<'a, 's>) -> Self {
        Self {
            scope,
            ast,
            branches: &active.branches,
        }
    }

    /// Where the lines of the level look up models and subckts: its definition,
    /// then its active branches
    pub(crate) fn defs(self) -> impl DoubleEndedIterator<Item = &'a AST<'s>> + Clone {
        once(self.ast).chain(self.branches.iter().copied())
    }
}

/// The definitions on the instance path `path`, from the top level down, each
/// with its active branches after it
pub(crate) fn path_defs<'a, 's>(
    path: &[PathLevel<'_, 'a, 's>],
) -> impl DoubleEndedIterator<Item = &'a AST<'s>> + Clone {
    path.iter().flat_map(|level| level.defs())
}

/// `path`, and the level `level` below it
pub(crate) fn below<'q, 'a, 's>(
    path: &[PathLevel<'q, 'a, 's>],
    level: PathLevel<'q, 'a, 's>,
) -> Vec<PathLevel<'q, 'a, 's>> {
    let mut all = Vec::with_capacity(path.len() + 1);
    all.extend_from_slice(path);
    all.push(level);
    all
}

/// The definition of the subckt `name`, seen from the definitions `defs` (from
/// the top down): the nearest one
pub(crate) fn resolve<'a, 's>(
    name: &str,
    defs: impl DoubleEndedIterator<Item = &'a AST<'s>>,
) -> Option<&'a Subckt<'s>> {
    let key = name.to_lowercase();
    defs.rev().find_map(|a| a.subckt.get(&key))
}

/// The definition that the line `x` enters from the level at the end of
/// `path`, below the definitions `expanding`; or why it cannot be entered
pub(crate) fn enter<'a, 's>(
    x: &instance::Subckt<'_>,
    path: &[PathLevel<'_, 'a, 's>],
    expanding: &[&'a Subckt<'s>],
) -> Result<&'a Subckt<'s>, SelectError> {
    let def = resolve(x.cktname, path_defs(path))
        .ok_or_else(|| SelectError::NoSubckt(x.cktname.to_string()))?;
    if x.nodes.len() != def.ports.len() {
        Err(SelectError::NodeCount {
            subckt: def.name.to_string(),
            ports: def.ports.len(),
            nodes: x.nodes.len(),
        })
    } else if expanding.iter().any(|s| ptr::eq(*s, def)) {
        Err(SelectError::Recursive(def.name.to_string()))
    } else if expanding.len() >= MAX_HIERARCHY_DEPTH {
        Err(SelectError::TooDeep(def.name.to_string()))
    } else {
        Ok(def)
    }
}

/// The parameters of an instance of `def` whose line passes `line`: its
/// `.subckt` defaults, `.param` statements and active `.if` branches, and the
/// values passed. Each value passed is computed now, so that a value passed
/// down a deep hierarchy is not a deep recursion later.
pub(crate) fn instance_scope<'p, 'a, 's>(
    scope: &'p Scope<'p>,
    def: &'a Subckt<'s>,
    line: &[KeyValue<'_>],
) -> (Scope<'p>, Active<'a, 's>) {
    let mut child = scope.child();
    child.define_shared(
        Identity::of(def),
        def.params.iter().chain(&def.ast.param),
        &def.ast.param_func,
    );
    let line = || line.iter().filter(|kv| !is_multiplier(kv));
    for kv in line() {
        child.pass(kv);
    }
    let mut active = Active::default();
    child.activate(&def.ast, &mut active);
    for kv in line() {
        _ = child.get(kv.k);
    }
    (child, active)
}

/// Whether `kv`, of an `X` line, is the `m` of the line: it multiplies the
/// instance, and the subckt does not see it (decks `x_m_*`)
pub(crate) fn is_multiplier(kv: &KeyValue<'_>) -> bool {
    kv.k.eq_ignore_ascii_case("m")
}

/// The lines of `ast` and of its active branches `branches`, in netlist
/// order
pub(crate) fn lines<'a, 's>(ast: &'a AST<'s>, branches: &[&'a AST<'s>]) -> Lines<'a, 's> {
    if ast.cond.is_empty() {
        Lines::Plain(ast.instance.iter())
    } else {
        let ordered = in_order(ast, branches, &|a| &a.instance, &|at| at.instance);
        Lines::Ordered(ordered.into_iter())
    }
}

/// The lines of a level (see [`lines`])
pub(crate) enum Lines<'a, 's> {
    /// A level with no `.if` block: its lines as they are
    Plain(std::slice::Iter<'a, Instance<'s>>),
    /// The lines of a level and of its active branches, in netlist order
    Ordered(std::vec::IntoIter<&'a Instance<'s>>),
}

impl<'a, 's> Iterator for Lines<'a, 's> {
    type Item = &'a Instance<'s>;

    #[inline]
    fn next(&mut self) -> Option<Self::Item> {
        match self {
            Lines::Plain(lines) => lines.next(),
            Lines::Ordered(lines) => lines.next(),
        }
    }
}

/// The error of a condition that could not be computed
pub(crate) fn condition_error(e: &CondError<'_, '_>) -> SelectError {
    SelectError::Condition {
        cond: e.cond.to_owned(),
        error: e.error.clone(),
    }
}

/// Where a walk down the hierarchy is: the instances above the current level,
/// and the subckts being expanded (to stop at a subckt that instantiates
/// itself)
pub(crate) struct Descent<'a, 's> {
    names: Vec<&'a str>,
    expanding: Vec<&'a Subckt<'s>>,
}

impl<'a, 's> Descent<'a, 's> {
    /// At the top level, or in an instance of `start` with no name
    pub(crate) fn new(start: Option<&'a Subckt<'s>>) -> Self {
        Self {
            names: Vec::new(),
            expanding: start.into_iter().collect(),
        }
    }

    /// Goes down into the instance `name` of `def`
    pub(crate) fn enter(&mut self, name: &'a str, def: &'a Subckt<'s>) {
        self.names.push(name);
        self.expanding.push(def);
    }

    /// Goes back up from [`Descent::enter`]
    pub(crate) fn leave(&mut self) {
        self.expanding.pop();
        self.names.pop();
    }

    /// The subckts being expanded, from the top down
    pub(crate) fn expanding(&self) -> &[&'a Subckt<'s>] {
        &self.expanding
    }

    /// The path of the line `name` of the current level (`Xa.Xb.name`)
    pub(crate) fn path_of(&self, name: &str) -> String {
        let size = self.names.iter().map(|p| p.len() + 1).sum::<usize>() + name.len();
        let mut path = String::with_capacity(size);
        for level in &self.names {
            path.push_str(level);
            path.push('.');
        }
        path.push_str(name);
        path
    }
}
