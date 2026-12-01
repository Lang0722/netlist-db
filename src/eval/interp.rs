//! The interpreter: the value of a parsed expression at a level, with the
//! calls of functions (built-in, statistical, and defined with `.param f(x)`).

use super::{
    error::EvalError,
    identity::Identity,
    math::{Op, binary, builtin, flag, is_simulation_function, is_statistical, truth},
    parse::Expr,
    resolve::{Flow, Flowing, STACK_BUDGET, kept},
    scope::{Def, Func, Scope},
};

/// How many different calls of functions defined with `.param f(x)` one evaluation
/// can compute
pub(super) const MAX_CALLS: usize = if cfg!(test) { 1 << 12 } else { 1 << 22 };

/// How deeply calls of functions defined with `.param f(x)` can nest
const MAX_CALL_DEPTH: usize = 64;

/// The arguments of the function being evaluated, by lowercase name
type Locals = [(String, f64)];

impl<'p> Scope<'p> {
    /// The value of `e` at this level. `locals`: the arguments of the function
    /// being evaluated; `depth`: how many calls of functions are under way.
    pub(super) fn eval_tree(&self, e: &Expr, locals: &Locals, depth: usize) -> Flowing {
        let eval = |e: &Expr| self.eval_tree(e, locals, depth);
        Ok(match e {
            Expr::Num(n) => *n,
            Expr::Var(name) => match locals.iter().find(|(k, _)| k == name) {
                Some((_, v)) => *v,
                None => self.read(name)?,
            },
            Expr::Neg(a) => -eval(a)?,
            Expr::Not(a) => flag(eval(a)? == 0.0),
            Expr::Cond(c, a, b) => {
                if truth(eval(c)?, self.session.mode()) {
                    eval(a)?
                } else {
                    eval(b)?
                }
            }
            Expr::Chain(first, rest) => self.eval_chain(first, rest, locals, depth)?,
            Expr::Call(name, args) => self.call(name, args, locals, depth)?,
        })
    }

    /// `first`, then the operators `rest` from left to right. `&&` and `||`
    /// read their right side only when it decides.
    fn eval_chain(
        &self,
        first: &Expr,
        rest: &[(Op, Expr)],
        locals: &Locals,
        depth: usize,
    ) -> Flowing {
        let mode = self.session.mode();
        let mut x = self.eval_tree(first, locals, depth)?;
        for (op, next) in rest {
            x = match op {
                Op::And if !truth(x, mode) => 0.0,
                Op::Or if truth(x, mode) => 1.0,
                op => binary(*op, x, self.eval_tree(next, locals, depth)?, mode),
            };
        }
        Ok(x)
    }

    /// The call `name(args)`. A function defined with `.param` hides a built-in
    /// one of the same name, also a statistical one (golden `stat_user_func`;
    /// `l='unif(1u,3u)'` with `.param unif(a,b)='(a+b)/2'` gives L=2u).
    fn call(&self, name: &str, args: &[Expr], locals: &Locals, depth: usize) -> Flowing {
        if is_simulation_function(name) {
            return Err(EvalError::NotStatic(format!("{name}(...)")).into());
        }
        let eval = |e: &Expr| self.eval_tree(e, locals, depth);
        match self.func(name) {
            Some((holder, f)) => self.call_user(name, holder, f, args, locals, depth),
            // the nominal value: the first argument
            None if is_statistical(name) => match args.first() {
                Some(nominal) => eval(nominal),
                None => Err(EvalError::Arguments {
                    function: name.to_owned(),
                    expected: "2 or more",
                    found: 0,
                }
                .into()),
            },
            None => {
                let values = args.iter().map(eval).collect::<Result<Vec<_>, _>>()?;
                let v = builtin(name, &values)
                    .unwrap_or_else(|| Err(EvalError::UnknownFunction(name.to_owned())))?;
                Ok(v)
            }
        }
    }

    /// The call `name(args)` of the function `f`, which the level `holder`
    /// defines with `.param`. Its names and calls are resolved at `holder`. The
    /// result of a call is kept for the outermost evaluation (see
    /// [`Session::calls`](super::session::Session)).
    fn call_user(
        &self,
        name: &str,
        holder: &Scope<'_>,
        f: &Func,
        args: &[Expr],
        locals: &Locals,
        depth: usize,
    ) -> Flowing {
        if f.args.len() != args.len() {
            return Err(EvalError::Arguments {
                function: name.to_owned(),
                expected: "as many",
                found: args.len(),
            }
            .into());
        }
        // (twice the budget: a chain of parameters stops first, at a name that
        // can be settled)
        if depth > MAX_CALL_DEPTH || self.session.stack_used() > 2 * STACK_BUDGET {
            return Err(EvalError::Recursive(name.to_owned()).into());
        }
        let values = args
            .iter()
            .map(|e| self.eval_tree(e, locals, depth))
            .collect::<Result<Vec<_>, _>>()?;
        let key = (
            Identity::of(f),
            values.iter().map(|v| v.to_bits()).collect(),
        );
        let calls = &self.session.calls;
        if let Some(v) = calls.borrow().get(&key) {
            return v.clone().map_err(Flow::Fail);
        }
        if calls.borrow().len() >= MAX_CALLS {
            return Err(EvalError::TooManyCalls(name.to_owned()).into());
        }
        let locals: Vec<_> = f.args.iter().cloned().zip(values).collect();
        let v = match &f.body {
            Def::Num(n) => Ok(*n),
            Def::Expr(body) => {
                let tree = self.session.parse(body)?;
                holder.eval_tree(&tree, &locals, depth + 1)
            }
            Def::Err(e) => Err(e.clone().into()),
        };
        // (a loop and the depth depend on the calls above this one)
        if let Some(kept) = kept(&v) {
            calls.borrow_mut().insert(key, kept);
        }
        v
    }
}
