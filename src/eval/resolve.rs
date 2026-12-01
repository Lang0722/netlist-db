//! The value of a parameter: which text wins, where it is evaluated, the
//! values kept, the parameters that depend on themselves, and chains of any
//! length (see the rules in [`crate::eval`]).
//!
//! How a read flows. Each public function runs one outermost evaluation
//! ([`Scope::outermost`]) in a [`Mode`]: a value, or the condition of an `.if`
//! line, which every function below passes on. The interpreter (`interp`)
//! meets a name that is not an argument of the function being evaluated and
//! calls [`Scope::read`] at its level. `read` finds the level that binds the
//! name (`find_at`: the `parhier` rule, see `lookup`) and notes a read past
//! [`HSPICE_READ_REACH`](super::HSPICE_READ_REACH). A name no level binds is
//! `pi`, `time` or `hertz` (0 in a value, not static in a condition), or
//! undefined. If the level is evaluating the text of that very name
//! (innermost), the text reads its own name: `read` takes the name at the
//! level above. Else [`Scope::follow`] runs at the binding level: `temper` is
//! not static in a condition; the value kept for the mode is used if there is
//! one; a name that the level is already evaluating is a loop
//! ([`Flow::Loop`]); a chain too long gives [`Flow::Restart`]. Then the level
//! takes the value passed on its instance line, else its `.param` or default,
//! and evaluates the text there (`value_of`, which parses the text once and
//! hands it to the interpreter, whose reads come back here). A value passed
//! whose text loops back to it is evaluated, as a whole, at the level above.
//! The result is kept in the level's cache for the mode.
//!
//! The per-level `active` stack holds the names whose text the level is
//! evaluating, innermost last. It finds loops (a name already on it), a text
//! that reads its own name (the name last on it), and a chain too long at one
//! level (its length).
//!
//! A loop, a call too deep and a restart are not kept by any cache (see
//! [`kept`]): they depend on where the evaluation started. The same name read
//! later, from elsewhere, can have a value (the level above evaluates a value
//! passed that loops; a chain gets further once more names are kept), and a
//! loop kept would come back as an error where there is none.
//!
//! Chains of any length. An evaluation that has followed [`MAX_CHAIN`] names
//! at one level, or used [`STACK_BUDGET`] bytes of stack (measured from the
//! address of a local at the start of the outermost evaluation, so that it
//! counts every frame, across levels and calls), gives up with
//! [`Flow::Restart`] at the name it was about to follow. The outermost
//! evaluation then settles that name ([`Scope::settle`]) with an empty stack:
//! it follows it, and the names that restart below it in turn, deepest first.
//! Each name settled leaves its value (or its error) in a cache, so each
//! round of `settle` keeps at least one more name, and the next attempt gets
//! further. There are finitely many names, so it ends: with the value, or
//! with an error if a name comes again in its own pending chain (a loop that
//! the empty stacks cannot see) or if a loop is met.

use super::{
    MAX_DEPTH,
    error::EvalError,
    interp::Frame,
    math::Mode,
    names::lower,
    scope::{Def, Scope},
};
use crate::ast::Value;
use std::f64::consts::PI;

/// How many names one level follows in a chain (`a='b'`, `b='c'`, ...) before
/// the evaluation starts again from the far name: the public [`MAX_DEPTH`]
const MAX_CHAIN: usize = MAX_DEPTH;

/// How much stack (in bytes) one evaluation uses before it starts again from the
/// far name, also across levels. A chain that crosses levels is longer than
/// [`MAX_CHAIN`] counts.
pub(super) const STACK_BUDGET: usize = 512 * 1024;

/// How a parameter is bound at a level (see [`Scope::binding`]): the value it
/// has there (the bits of a number, or the error that computing it gave), if
/// this level or one above binds it. An error is kept as its text: what a
/// reader of the result sees. Two different errors can read the same (the
/// syntax errors of the texts "1+` in `2`` in `1+" and "2`` in `1+"), so the
/// keys built on this compare their text, not the errors.
pub(crate) type Binding = Option<Result<u64, String>>;

/// Why an evaluation inside the outermost one gives no value. Only the
/// outermost evaluation makes an [`EvalError`] of it (see [`Scope::outermost`]).
#[derive(Debug)]
pub(super) enum Flow {
    /// The value cannot be computed, wherever the evaluation started
    Fail(EvalError),
    /// The evaluation of the parameter `0` came back to it at the level that
    /// is evaluating it: its text leads back to it through other names. If
    /// `0` is a value passed, the level evaluates its text above (see
    /// [`Scope::follow`]); else it is the error [`EvalError::Recursive`].
    Loop(String),
    /// A call of the function `0` nested too deeply: more than `MAX_CALL_DEPTH`
    /// calls (see `interp`), or past twice [`STACK_BUDGET`]. It is the error
    /// [`EvalError::Recursive`] too.
    CallTooDeep(String),
    /// The parameter `name`, which the level of height `height` binds (how
    /// many levels are above it), is out of reach of the stack: a long chain of
    /// others leads to it. The outermost evaluation settles it and starts again
    /// (see [`Scope::settle`]).
    Restart { name: String, height: usize },
}

impl Flow {
    /// The name of a [`Flow::Loop`] or of a [`Flow::CallTooDeep`]. The rule of
    /// a value passed that leads back to it looks at the name only, so a call
    /// too deep of a function with the name of the value counts as a loop of
    /// it.
    fn looped(&self) -> Option<&str> {
        match self {
            Flow::Loop(name) | Flow::CallTooDeep(name) => Some(name),
            Flow::Fail(_) | Flow::Restart { .. } => None,
        }
    }
}

impl From<EvalError> for Flow {
    /// An error as a flow. A parameter set to the error [`EvalError::Recursive`]
    /// (with [`Scope::set`]) reads as the loop that the error names, as it would
    /// if the loop were here.
    fn from(e: EvalError) -> Self {
        match e {
            EvalError::Recursive(name) => Flow::Loop(name),
            e => Flow::Fail(e),
        }
    }
}

/// A value, or why there is none, inside the outermost evaluation
pub(super) type Flowing = Result<f64, Flow>;

/// What a cache keeps of `v`: nothing for a loop, a call too deep or a
/// restart, which depend on where the evaluation started (read later, the name
/// may have a value, and a chain gets further next time)
#[inline]
pub(super) fn kept(v: &Flowing) -> Option<Result<f64, EvalError>> {
    match v {
        Ok(v) => Some(Ok(*v)),
        Err(Flow::Fail(e)) => Some(Err(e.clone())),
        Err(Flow::Loop(_) | Flow::CallTooDeep(_) | Flow::Restart { .. }) => None,
    }
}

impl<'p> Scope<'p> {
    /// The value of the parameter `name`
    pub fn get(&self, name: &str) -> Result<f64, EvalError> {
        self.outermost(Mode::Value, || self.read(name, Mode::Value))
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
        self.outermost(Mode::Value, || self.eval_text(expr, Mode::Value))
    }

    /// How the parameter `name` is bound, seen from this level: what decides
    /// its value here, and in the levels below that do not bind it
    /// themselves (with `parhier=global`, in all those below). Two levels
    /// with the same bindings for the parameters that an expression reads
    /// give it the same value.
    pub(crate) fn binding(&self, name: &str) -> Binding {
        let key = lower(name);
        self.find(&key).map(|s| {
            s.outermost(Mode::Value, || s.follow(&key, Mode::Value))
                .map(f64::to_bits)
                .map_err(|e| e.to_string())
        })
    }

    /// The value of the parameter `name`, read at this level in `mode`
    pub(super) fn read(&self, name: &str, mode: Mode) -> Flowing {
        let key = lower(name);
        let key: &str = &key;
        let Some((levels, scope)) = self.find_at(key) else {
            return match key {
                "pi" => Ok(PI),
                // simulation variables: they read 0 in a value, and a condition
                // cannot read them, as measured (decks `p_time_in_expr`, `sv_hertz*`)
                "time" | "hertz" if mode == Mode::Value => Ok(0.0),
                "time" | "hertz" => Err(EvalError::NotStatic(key.to_owned()).into()),
                _ => Err(EvalError::Undefined(name.to_owned()).into()),
            };
        };
        self.note_read(key, levels);
        if self.evaluates(key) {
            // a text that reads its own name: the name at the level above.
            // (This level binds the name, and the parameter rule finds it here:
            // `scope` is this level, where the name is a loop.)
            debug_assert!(core::ptr::eq(scope, self));
            return match self.parent.and_then(|p| p.find_at(key)) {
                Some((levels, above)) => {
                    self.note_read(key, levels + 1);
                    above.follow(key, mode)
                }
                None => Err(Flow::Loop(key.to_owned())),
            };
        }
        scope.follow(key, mode)
    }

    /// Whether the text being evaluated at this level, innermost, is that of
    /// `key`: a read of `key` is then a read of its own name
    fn evaluates(&self, key: &str) -> bool {
        self.values
            .active
            .borrow()
            .last()
            .is_some_and(|k| **k == *key)
    }

    /// The value of the expression `expr`, at this level
    fn eval_text(&self, expr: &str, mode: Mode) -> Flowing {
        let tree = self.session.parse(expr)?;
        let v = self.eval_tree(&tree, Frame::outside(mode))?;
        if v.is_finite() {
            Ok(v)
        } else {
            Err(EvalError::NotFinite(expr.to_owned()).into())
        }
    }

    /// The value of a definition, evaluated at this level
    fn value_of(&self, def: &Def, mode: Mode) -> Flowing {
        match def {
            Def::Num(n) => Ok(*n),
            Def::Expr(e) => self.eval_text(e, mode),
            Def::Err(e) => Err(e.clone().into()),
        }
    }

    /// The result of `compute`, as one outermost evaluation in `mode` (the mode
    /// of `compute` too): it starts the measures of the stack and of the calls,
    /// and it resolves a chain that is too long for the stack (see
    /// [`Scope::settle`]). No evaluation is under way: the functions inside one
    /// call each other, not this one.
    pub(super) fn outermost(
        &self,
        mode: Mode,
        compute: impl Fn() -> Flowing,
    ) -> Result<f64, EvalError> {
        let session = &self.session;
        debug_assert!(!session.under_way(), "an evaluation inside another one");
        session.start();
        let v = loop {
            match compute() {
                Ok(v) => break Ok(v),
                Err(Flow::Fail(e)) => break Err(e),
                Err(Flow::Loop(name) | Flow::CallTooDeep(name)) => {
                    break Err(EvalError::Recursive(name));
                }
                Err(Flow::Restart { name, height }) => {
                    if let Err(looped) = self.settle(name, height, mode) {
                        break Err(looped);
                    }
                }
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
    fn settle(&self, far: String, height: usize, mode: Mode) -> Result<(), EvalError> {
        let mut pending = vec![(far, height)];
        while let Some((name, height)) = pending.last() {
            let level = self
                .levels()
                .nth(self.height() - height)
                .expect("an evaluation reads the levels above it");
            match level.follow(name, mode) {
                Err(Flow::Restart {
                    name: next,
                    height: at,
                }) => {
                    // (a name comes again only in a loop)
                    if pending.iter().any(|(n, h)| *n == next && *h == at) {
                        return Err(EvalError::Recursive(next));
                    }
                    pending.push((next, at));
                }
                // (the cache does not keep a loop, so this name would come again)
                Err(Flow::Loop(looped) | Flow::CallTooDeep(looped)) => {
                    return Err(EvalError::Recursive(looped));
                }
                Ok(_) | Err(Flow::Fail(_)) => {
                    pending.pop();
                }
            }
        }
        Ok(())
    }

    /// The value of `key`, which this level binds, in `mode`, with the stack
    /// as it is
    fn follow(&self, key: &str, mode: Mode) -> Flowing {
        if key == "temper" && mode == Mode::Condition {
            return Err(EvalError::NotStatic("temper".to_owned()).into());
        }
        let cache = self.values.cache(mode);
        if let Some(v) = cache.borrow().get(key) {
            return v.clone().map_err(Flow::Fail);
        }
        let active = &self.values.active;
        if active.borrow().iter().any(|k| **k == *key) {
            return Err(Flow::Loop(key.to_owned()));
        }
        if active.borrow().len() >= MAX_CHAIN || self.session.stack_used() > STACK_BUDGET {
            return Err(Flow::Restart {
                name: key.to_owned(),
                height: self.height(),
            });
        }
        let passed = self.passed.get_key_value(key);
        let (name, def) = passed
            .or_else(|| self.statements.params.get_key_value(key))
            .expect("this level binds the name");
        active.borrow_mut().push(name.clone());
        let mut v = self.value_of(def, mode);
        active.borrow_mut().pop();
        // a value passed whose text leads back to it: as a whole, above
        if let Err(looped) = &v
            && looped.looped() == Some(key)
            && let (Some((_, def)), Some(parent)) = (passed, self.parent)
        {
            v = parent.value_of(def, mode).map_err(|e| match e {
                Flow::Restart { .. } => e,
                Flow::Fail(_) | Flow::Loop(_) | Flow::CallTooDeep(_) => Flow::Loop(key.to_owned()),
            });
        }
        if let Some(kept) = kept(&v) {
            cache.borrow_mut().insert(name.clone(), kept);
        }
        v
    }
}
