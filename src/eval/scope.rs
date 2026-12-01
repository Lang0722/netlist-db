//! [`Scope`]: the parameters of one level of the hierarchy, and how they are
//! defined there.

use super::{
    error::EvalError,
    identity::Identity,
    lookup::ParHier,
    math::Mode,
    names::{function_key, lower},
    session::Session,
};
use crate::ast::{KeyValue, ParamFunc, Value};
use rustc_hash::FxHashMap as HashMap;
use std::{cell::RefCell, rc::Rc};

/// What defines a parameter or the body of a function
#[derive(Debug, Clone)]
pub(super) enum Def {
    Num(f64),
    Expr(String),
    Err(EvalError),
}

impl From<Result<f64, EvalError>> for Def {
    fn from(value: Result<f64, EvalError>) -> Self {
        match value {
            Ok(n) => Def::Num(n),
            Err(e) => Def::Err(e),
        }
    }
}

impl From<&Value<'_>> for Def {
    fn from(value: &Value<'_>) -> Self {
        match value {
            Value::Num(n) => Def::Num(*n),
            Value::Expr(e) => Def::Expr(e.to_string()),
        }
    }
}

/// A function defined with `.param f(a, b) = 'expr'`
#[derive(Debug, Clone)]
pub(super) struct Func {
    pub(super) args: Vec<String>,
    pub(super) body: Def,
}

/// The parameters of a level, by lowercase name
pub(super) type Params = HashMap<Rc<str>, Def>;
/// The functions of a level, by lowercase name
type Funcs = HashMap<String, Func>;

/// The `.param` statements, `.subckt` defaults and functions of a level. The
/// instances of a definition share them (see [`Scope::define_shared`]).
#[derive(Debug, Clone, Default)]
pub(super) struct Statements {
    pub(super) params: Rc<Params>,
    pub(super) funcs: Rc<Funcs>,
}

impl Statements {
    /// See [`Scope::define`]
    fn define(&mut self, kv: &KeyValue<'_>) {
        let body = Def::from(&kv.v);
        if let Some((name, args)) = function_key(kv.k) {
            Rc::make_mut(&mut self.funcs).insert(name, Func { args, body });
        } else {
            Rc::make_mut(&mut self.params).insert(Rc::from(&*lower(kv.k)), body);
        }
    }

    /// See [`Scope::define_func`]
    fn define_func(&mut self, f: &ParamFunc<'_>) {
        let args = f.args.iter().map(|a| a.to_ascii_lowercase()).collect();
        let body = Def::from(&Value::Expr(f.body));
        Rc::make_mut(&mut self.funcs).insert(f.name.to_ascii_lowercase(), Func { args, body });
    }
}

/// The values of the parameters of a level, or the errors that computing them gave
pub(super) type Values = RefCell<HashMap<Rc<str>, Result<f64, EvalError>>>;

/// The values computed at a level, and the evaluations under way there
#[derive(Debug, Default)]
pub(super) struct LevelValues {
    /// the values of the parameters, for each [`Mode`]
    caches: [Values; 2],
    /// parameters being evaluated, to find the ones that depend on themselves
    pub(super) active: RefCell<Vec<Rc<str>>>,
}

impl LevelValues {
    /// The values computed for `mode`
    pub(super) fn cache(&self, mode: Mode) -> &Values {
        &self.caches[match mode {
            Mode::Value => 0,
            Mode::Condition => 1,
        }]
    }

    fn clear(&mut self) {
        for cache in &mut self.caches {
            cache.get_mut().clear();
        }
    }
}

/// The parameters of one level of the hierarchy: the top level, or one
/// subckt instance (its `.subckt` defaults, its local `.param` statements and
/// the values passed on the instance line).
#[derive(Debug)]
pub struct Scope<'p> {
    pub(super) parent: Option<&'p Scope<'p>>,
    pub(super) parhier: ParHier,
    pub(super) statements: Statements,
    /// values passed on the instance line: they hide `statements`
    pub(super) passed: Params,
    pub(super) values: LevelValues,
    /// what all the levels of this hierarchy share
    pub(super) session: Rc<Session>,
}

impl Scope<'static> {
    /// An empty top level
    pub fn new(parhier: ParHier) -> Self {
        Scope {
            parent: None,
            parhier,
            statements: Statements::default(),
            passed: Params::default(),
            values: LevelValues::default(),
            session: Rc::default(),
        }
    }
}

impl<'p> Scope<'p> {
    /// An empty level below this one (a subckt instance)
    pub fn child(&'p self) -> Scope<'p> {
        Scope {
            parent: Some(self),
            parhier: self.parhier,
            statements: Statements::default(),
            passed: Params::default(),
            values: LevelValues::default(),
            session: self.session.clone(),
        }
    }

    pub fn parhier(&self) -> ParHier {
        self.parhier
    }

    /// Define a parameter at this level, from an assignment of a `.param` or
    /// `.subckt` line: `name=value`, or a function `name(a, b)='expr'`. A
    /// later definition of the same name replaces an earlier one.
    pub fn define(&mut self, kv: &KeyValue<'_>) {
        self.statements.define(kv);
        self.values.clear();
    }

    /// Define a function, as `.param f(x)='...'` does
    pub fn define_func(&mut self, f: &ParamFunc<'_>) {
        self.statements.define_func(f);
        self.values.clear();
    }

    /// Define a parameter with a value (or the error that computing it gave),
    /// as a `.param` statement of this level would
    pub fn set(&mut self, name: &str, value: Result<f64, EvalError>) {
        Rc::make_mut(&mut self.statements.params).insert(Rc::from(&*lower(name)), value.into());
        self.values.clear();
    }

    /// Pass a value to this level, as the line of a subckt instance does
    /// (`X1 a b inv w='2*p'`). It is evaluated at this level (see the module's
    /// documentation).
    pub fn pass(&mut self, kv: &KeyValue<'_>) {
        self.passed.insert(Rc::from(&*lower(kv.k)), (&kv.v).into());
        self.values.clear();
    }

    /// Defines `params` and `funcs` at a new level, as [`Scope::define`] and
    /// [`Scope::define_func`] do. `id` names the definition that holds them. All its
    /// instances share one copy, so that an instance costs little. A later
    /// definition at one level makes a copy for that level.
    pub(crate) fn define_shared<'k, 'v: 'k>(
        &mut self,
        id: Identity,
        params: impl Iterator<Item = &'k KeyValue<'v>>,
        funcs: &[ParamFunc<'_>],
    ) {
        let known = self.session.shared.borrow().get(&id).cloned();
        self.statements = known.unwrap_or_else(|| {
            let mut statements = Statements::default();
            for kv in params {
                statements.define(kv);
            }
            for f in funcs {
                statements.define_func(f);
            }
            self.session
                .shared
                .borrow_mut()
                .insert(id, statements.clone());
            statements
        });
    }

    /// Defines the plain `.param` statements of a level, from a list and its
    /// function definitions
    pub(super) fn define_all(&mut self, params: &[KeyValue<'_>], funcs: &[ParamFunc<'_>]) {
        for kv in params {
            self.define(kv);
        }
        for f in funcs {
            self.define_func(f);
        }
    }

    /// Whether this level (not one above) binds `key`, a lowercase name
    #[inline]
    pub(super) fn binds(&self, key: &str) -> bool {
        self.passed.contains_key(key) || self.statements.params.contains_key(key)
    }

    /// Whether `name` is defined at this level (not above)
    pub fn defines(&self, name: &str) -> bool {
        self.binds(&lower(name))
    }
}
