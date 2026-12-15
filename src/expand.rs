//! A walk of the expanded hierarchy of a netlist ([`AST::expand`]): each
//! instance with its own parameters, its active `.if` branches, and the
//! definitions that its lines see, as HSPICE expands it.
//!
//! The [`Visitor`] is asked before the walk enters an instance, so a tool
//! that has seen the same instance before (the same definition with the
//! same parameters) can pass it by: the walk then costs the instances that
//! differ, not all of them. The model selector ([`crate::models`]) walks
//! the same way, with the same rules.
use crate::{
    AST, Subckt,
    ast::Model,
    eval::Scope,
    instance::{Instance, InstanceCtx},
    models::{
        path::{Descent, PathLevel, below, enter, instance_scope, lines, path_defs},
        walk::Start,
    },
};

/// One instance on the walk: the top level, or an instance of a subckt.
pub struct Level<'q, 'a, 's> {
    /// The instance path: the top level first, this instance last
    path: &'q [PathLevel<'q, 'a, 's>],
}

impl<'q, 'a, 's> Level<'q, 'a, 's> {
    fn own(&self) -> PathLevel<'q, 'a, 's> {
        *self.path.last().expect("the top level at least")
    }

    /// The parameters of the instance.
    pub fn scope(&self) -> &'q Scope<'q> {
        self.own().scope
    }

    /// The statements of the instance: those of its definition, then
    /// those of each active branch of its `.if` blocks.
    pub fn statements(&self) -> impl Iterator<Item = &'a AST<'s>> + use<'q, 'a, 's> {
        self.own().defs()
    }

    /// The `.model` cards that a line of the instance sees: those of its
    /// own level first, then those of each level above, to the top level.
    pub fn models(&self) -> impl Iterator<Item = &'a Model<'s>> + use<'q, 'a, 's> {
        path_defs(self.path).rev().flat_map(|ast| &ast.model)
    }
}

/// What [`AST::expand`] calls on its way.
pub trait Visitor<'a, 's> {
    /// The walk starts at `level`: the top level, or an instance of the
    /// subckt `def` with its default parameters.
    fn start(&mut self, def: Option<&'a Subckt<'s>>, level: &Level<'_, 'a, 's>);

    /// A line of the instance `level`. An `X` line comes here only when it
    /// enters no definition: none is visible, its node count is not the
    /// port count, or the definition is being expanded above it.
    fn line(&mut self, line: &'a Instance<'s>, level: &Level<'_, 'a, 's>);

    /// The `X` line `line` makes the instance `inside` of `def`. Returns
    /// whether to walk the lines of that instance; [`Visitor::leave`]
    /// follows them.
    fn enter(
        &mut self,
        line: &'a Instance<'s>,
        def: &'a Subckt<'s>,
        inside: &Level<'_, 'a, 's>,
    ) -> bool;

    /// The lines of the instance that the last open [`Visitor::enter`]
    /// went into are done.
    fn leave(&mut self);
}

impl<'s> AST<'s> {
    /// Walks the expanded hierarchy from the top level, or from an
    /// instance of the subckt `subckt` with its default parameters.
    /// `None` when there is no such subckt.
    pub fn expand<'a>(
        &'a self,
        subckt: Option<&str>,
        visitor: &mut impl Visitor<'a, 's>,
    ) -> Option<()> {
        let (done, _far_reads) = self.with_start(subckt, |start: Start<'_, 'a, 's>| {
            visitor.start(start.def, &Level { path: start.path });
            let mut walk = Walk {
                visitor,
                descent: Descent::new(start.def),
            };
            walk.lines_of(start.path);
        })?;
        Some(done)
    }
}

struct Walk<'v, 'a, 's, V> {
    visitor: &'v mut V,
    descent: Descent<'a, 's>,
}

impl<'a, 's, V: Visitor<'a, 's>> Walk<'_, 'a, 's, V> {
    /// The lines of the instance at the end of `path`.
    fn lines_of(&mut self, path: &[PathLevel<'_, 'a, 's>]) {
        let own = path.last().expect("the top level at least");
        // (an `.if` block whose condition has no value gives no lines)
        for line in lines(own.ast, own.branches) {
            self.line(line, path);
        }
    }

    fn line(&mut self, line: &'a Instance<'s>, path: &[PathLevel<'_, 'a, 's>]) {
        let entered = match &line.ctx {
            InstanceCtx::Subckt(x) => enter(x, path, self.descent.expanding())
                .ok()
                .map(|def| (x, def)),
            _ => None,
        };
        let Some((x, def)) = entered else {
            return self.visitor.line(line, &Level { path });
        };
        let scope = path.last().expect("the top level at least").scope;
        let (child, active) = instance_scope(scope, def, &x.params);
        let inner = below(path, PathLevel::new(&child, &def.ast, &active));
        if self.visitor.enter(line, def, &Level { path: &inner }) {
            self.descent.enter(line.name, def);
            self.lines_of(&inner);
            self.descent.leave();
            self.visitor.leave();
        }
    }
}
