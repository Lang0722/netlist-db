//! The value of a parameter: which text wins, where it is evaluated, the
//! values kept, the parameters that depend on themselves, and chains of any
//! length (see the rules in [`crate::eval`]).

use super::{
    MAX_DEPTH,
    error::EvalError,
    math::Mode,
    names::lower,
    scope::{Def, Scope},
};
use crate::ast::Value;
use std::f64::consts::PI;

/// How much stack (in bytes) one evaluation uses before it starts again from the
/// far name, also across levels. A chain that crosses levels is longer than
/// [`MAX_DEPTH`] counts.
pub(super) const STACK_BUDGET: usize = 512 * 1024;

/// How a parameter is bound at a level (see [`Scope::binding`]): the value it
/// has there (the bits of a number, or the error that computing it gave), if
/// this level or one above binds it.
pub(crate) type Binding = Option<Result<u64, String>>;

impl<'p> Scope<'p> {
    /// The value of the parameter `name`
    pub fn get(&self, name: &str) -> Result<f64, EvalError> {
        let key = lower(name);
        let key: &str = &key;
        match self.find_at(key) {
            Some((levels, scope)) => {
                self.note_read(key, levels);
                match scope.value_here(key) {
                    // a text that reads its own name: the name at the level above
                    Err(EvalError::Recursive(looped))
                        if looped == key
                            && self
                                .values
                                .active
                                .borrow()
                                .last()
                                .is_some_and(|k| **k == *key) =>
                    {
                        match self.parent.and_then(|p| p.find_at(key)) {
                            Some((levels, above)) => {
                                self.note_read(key, levels + 1);
                                above.value_here(key)
                            }
                            None => Err(EvalError::Recursive(looped)),
                        }
                    }
                    result => result,
                }
            }
            None => match key {
                "pi" => Ok(PI),
                // simulation variables: they read 0 in a value, and a condition
                // cannot read them, as measured (decks `p_time_in_expr`, `sv_hertz*`)
                "time" | "hertz" if self.session.mode() == Mode::Value => Ok(0.0),
                "time" | "hertz" => Err(EvalError::NotStatic(key.to_owned())),
                _ => Err(EvalError::Undefined(name.to_owned())),
            },
        }
    }

    /// The value of `v`
    pub fn eval(&self, v: &Value<'_>) -> Result<f64, EvalError> {
        match v {
            Value::Num(n) => Ok(*n),
            Value::Expr(e) => self.eval_str(e),
        }
    }

    /// The value of the expression `expr`
    pub fn eval_str(&self, expr: &str) -> Result<f64, EvalError> {
        let tree = self.session.parse(expr)?;
        let v = self.outermost(|| self.eval_tree(&tree, &[], 0))?;
        if v.is_finite() {
            Ok(v)
        } else {
            Err(EvalError::NotFinite(expr.to_owned()))
        }
    }

    /// How the parameter `name` is bound, seen from this level: what decides
    /// its value here, and in the levels below that do not bind it
    /// themselves (with `parhier=global`, in all those below). Two levels
    /// with the same bindings for the parameters that an expression reads
    /// give it the same value.
    pub(crate) fn binding(&self, name: &str) -> Binding {
        let key = lower(name);
        self.find(&key).map(|s| {
            s.value_here(&key)
                .map(f64::to_bits)
                .map_err(|e| e.to_string())
        })
    }

    /// The value of a definition, evaluated at this level
    pub(super) fn value_of(&self, def: &Def) -> Result<f64, EvalError> {
        match def {
            Def::Num(n) => Ok(*n),
            Def::Expr(e) => self.eval_str(e),
            Def::Err(e) => Err(e.clone()),
        }
    }

    /// The value of `key`, which this level binds
    fn value_here(&self, key: &str) -> Result<f64, EvalError> {
        self.outermost(|| self.follow(key))
    }

    /// The result of `compute`. If no evaluation is under way, this one is the
    /// outermost: it starts the measures of the stack and of the calls, and it
    /// resolves a chain that is too long for the stack (see [`Scope::settle`]).
    pub(super) fn outermost(
        &self,
        compute: impl Fn() -> Result<f64, EvalError>,
    ) -> Result<f64, EvalError> {
        let session = &self.session;
        if session.under_way() {
            return compute();
        }
        session.start();
        let v = loop {
            match compute() {
                Err(EvalError::TooDeep(far, height)) => {
                    if let Err(looped) = self.settle(far, height) {
                        break Err(looped);
                    }
                }
                v => break v,
            }
        };
        session.finish();
        v
    }

    /// Computes the parameter `far` at the level of height `height`, and the ones
    /// it leads to. The first value comes with an empty stack, and the cache keeps
    /// it. So the next evaluation of `far` gets further. HSPICE reads a chain of
    /// any length (decks `c_*`, `r_*`). The error: a name that comes again in a
    /// chain too long for the stack, or a loop.
    fn settle(&self, far: String, height: usize) -> Result<(), EvalError> {
        let mut pending = vec![(far, height)];
        while let Some((name, height)) = pending.last() {
            let level = self
                .levels()
                .nth(self.height() - height)
                .expect("an evaluation reads the levels above it");
            match level.follow(name) {
                Err(EvalError::TooDeep(next, at)) => {
                    // (a name comes again only in a loop)
                    if pending.iter().any(|(n, h)| *n == next && *h == at) {
                        return Err(EvalError::Recursive(next));
                    }
                    pending.push((next, at));
                }
                // (the cache does not keep a loop, so this name would come again)
                Err(EvalError::Recursive(looped)) => return Err(EvalError::Recursive(looped)),
                _ => {
                    pending.pop();
                }
            }
        }
        Ok(())
    }

    /// The value of `key`, with the stack as it is, or [`EvalError::TooDeep`]
    fn follow(&self, key: &str) -> Result<f64, EvalError> {
        let mode = self.session.mode();
        if key == "temper" && mode == Mode::Condition {
            return Err(EvalError::NotStatic("temper".to_owned()));
        }
        let cache = self.values.cache(mode);
        if let Some(v) = cache.borrow().get(key) {
            return v.clone();
        }
        let active = &self.values.active;
        if active.borrow().iter().any(|k| **k == *key) {
            return Err(EvalError::Recursive(key.to_owned()));
        }
        if active.borrow().len() >= MAX_DEPTH || self.session.stack_used() > STACK_BUDGET {
            return Err(EvalError::TooDeep(key.to_owned(), self.height()));
        }
        let passed = self.passed.get_key_value(key);
        let (name, def) = passed
            .or_else(|| self.statements.params.get_key_value(key))
            .expect("this level binds the name");
        active.borrow_mut().push(name.clone());
        let mut v = self.value_of(def);
        active.borrow_mut().pop();
        // a value passed whose text leads back to it: as a whole, above
        if matches!(&v, Err(EvalError::Recursive(looped)) if looped == key)
            && let (Some((_, def)), Some(parent)) = (passed, self.parent)
        {
            v = parent.value_of(def).map_err(|e| match e {
                EvalError::TooDeep(..) => e,
                _ => EvalError::Recursive(key.to_owned()),
            });
        }
        // (a cycle depends on the name where the evaluation started: read
        // later, this name may have a value. A chain gets further next time.)
        if !matches!(v, Err(EvalError::Recursive(_) | EvalError::TooDeep(..))) {
            cache.borrow_mut().insert(name.clone(), v.clone());
        }
        v
    }
}
