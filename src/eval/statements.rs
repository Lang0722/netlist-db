//! The definitions of a level as its lines write them: the `.param`
//! statements, the `.subckt` defaults and the functions defined with
//! `.param f(x)` ([`Statements`]), each a number, a text or an error
//! ([`Def`]). The instances of one definition share one copy (see
//! [`Session`](super::session::Session)); a [`Scope`](super::Scope) adds the
//! values passed on its instance line and the values computed.

use super::{
    error::EvalError,
    names::{function_key, lower},
};
use crate::ast::{KeyValue, ParamFunc, Value};
use rustc_hash::FxHashMap as HashMap;
use std::rc::Rc;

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
/// instances of a definition share them (see
/// [`Scope::define_shared`](super::Scope::define_shared)).
#[derive(Debug, Clone, Default)]
pub(super) struct Statements {
    pub(super) params: Rc<Params>,
    pub(super) funcs: Rc<Funcs>,
}

impl Statements {
    /// See [`Scope::define`](super::Scope::define)
    pub(super) fn define(&mut self, kv: &KeyValue<'_>) {
        let body = Def::from(&kv.v);
        if let Some((name, args)) = function_key(kv.k) {
            Rc::make_mut(&mut self.funcs).insert(name, Func { args, body });
        } else {
            Rc::make_mut(&mut self.params).insert(Rc::from(&*lower(kv.k)), body);
        }
    }

    /// See [`Scope::define_func`](super::Scope::define_func)
    pub(super) fn define_func(&mut self, f: &ParamFunc<'_>) {
        let args = f.args.iter().map(|a| a.to_ascii_lowercase()).collect();
        let body = Def::from(&Value::Expr(f.body));
        Rc::make_mut(&mut self.funcs).insert(f.name.to_ascii_lowercase(), Func { args, body });
    }
}
