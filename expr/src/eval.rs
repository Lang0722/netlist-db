//! Evaluation of an [`Expr`] against a caller-provided [`Env`].

use crate::builtins;
use crate::error::{Caveat, EvalError};
use crate::parse::{BinOp, Expr, UnOp};

/// Supplies parameter values and user `.param` functions to [`eval`].
/// Names are ASCII lowercase.
///
/// The environment reports why it has no value for a name or a call (a
/// cycle, a name it does not know, …) as a value of its own type
/// [`Env::Error`]. [`eval`] stops at the first failure and returns it
/// unchanged; a failure the evaluator finds itself is an [`EvalError`],
/// which it turns into an `Error` with [`From`]. An environment with no
/// failures of its own uses `type Error = EvalError`.
pub trait Env {
    /// The failure of a name or a call.
    type Error: From<EvalError>;
    /// The value of parameter `name`. `eval` asks for `temper` here too.
    fn var(&mut self, name: &str) -> Valued<Self::Error>;
    /// Calls user function `name`, or returns `None` if there is none.
    /// [`eval`] asks here first, also for the name of a built-in function:
    /// `None` then calls the built-in. HSPICE uses a `.param` function with
    /// the name of a built-in where one is visible (golden
    /// `func_shadow_top`, `func_shadow_sub`, `func_shadow_scope`).
    fn user_fn(&mut self, name: &str, args: &[f64]) -> Option<Valued<Self::Error>>;
}

/// A value and its caveats, or the failure `E`.
type Valued<E> = Result<(f64, Vec<Caveat>), E>;

/// Evaluates `e`. Returns the value and its caveats (no duplicates).
///
/// [`Env::user_fn`] is asked before the built-in functions. `? :`, `&&` and
/// `||` evaluate only the side they need. A result that is not a finite
/// number is an [`EvalError::Domain`] error, never a value. This includes a
/// value that the [`Env`] returns for a name or a user function. The first
/// failure stops the evaluation: a failure of the [`Env`] is returned as it
/// is, one of the evaluator as an [`EvalError`] turned into `E::Error`.
pub fn eval<E: Env + ?Sized>(e: &Expr, env: &mut E) -> Valued<E::Error> {
    let mut caveats = Vec::new();
    let v = eval_into(e, env, &mut caveats)?;
    Ok((v, caveats))
}

/// Adds `c` to `caveats` unless it is already there.
fn add_caveat(caveats: &mut Vec<Caveat>, c: Caveat) {
    if !caveats.contains(&c) {
        caveats.push(c);
    }
}

fn eval_into<E: Env + ?Sized>(
    e: &Expr,
    env: &mut E,
    caveats: &mut Vec<Caveat>,
) -> Result<f64, E::Error> {
    let truth = |b: bool| if b { 1.0 } else { 0.0 };
    match e {
        Expr::Num(v) => finite(*v, || "number is out of range".into()),
        Expr::Ident(name) => {
            let (v, cs) = env.var(name)?;
            cs.into_iter().for_each(|c| add_caveat(caveats, c));
            if name == "temper" {
                add_caveat(caveats, Caveat::Temper);
            }
            finite(v, || format!("'{name}' is not a finite number"))
        }
        Expr::Call { name, args } => {
            let vals = args
                .iter()
                .map(|a| eval_into(a, env, caveats))
                .collect::<Result<Vec<_>, _>>()?;
            let (v, cs) = match env.user_fn(name, &vals) {
                Some(result) => result?,
                None => match builtins::call(name, &vals) {
                    Some(result) => {
                        let (v, c) = result?;
                        (v, c.into_iter().collect())
                    }
                    None => {
                        let why = format!("unknown function '{name}'");
                        return Err(EvalError::BadCall(why).into());
                    }
                },
            };
            cs.into_iter().for_each(|c| add_caveat(caveats, c));
            finite(v, || format!("{name}() is not a finite number"))
        }
        Expr::Unary { op, e } => {
            let v = eval_into(e, env, caveats)?;
            Ok(match op {
                UnOp::Neg => -v,
                UnOp::Plus => v,
                UnOp::Not => truth(v == 0.0),
            })
        }
        Expr::Binary {
            op: BinOp::And,
            l,
            r,
        } => {
            let v = is_true(eval_into(l, env, caveats)?) && is_true(eval_into(r, env, caveats)?);
            Ok(truth(v))
        }
        Expr::Binary {
            op: BinOp::Or,
            l,
            r,
        } => {
            let v = is_true(eval_into(l, env, caveats)?) || is_true(eval_into(r, env, caveats)?);
            Ok(truth(v))
        }
        Expr::Binary { op, l, r } => {
            let a = eval_into(l, env, caveats)?;
            let b = eval_into(r, env, caveats)?;
            let v = match op {
                BinOp::Pow => power(a, b),
                BinOp::Mul => a * b,
                BinOp::Div if b == 0.0 => a * DIVIDE_BY_ZERO,
                BinOp::Div => a / b,
                BinOp::Add => a + b,
                BinOp::Sub => a - b,
                BinOp::Lt => truth(a < b && !near(a, b)),
                BinOp::Le => truth(a < b || near(a, b)),
                BinOp::Gt => truth(a > b && !near(a, b)),
                BinOp::Ge => truth(a > b || near(a, b)),
                BinOp::Eq => truth(near(a, b)),
                BinOp::Ne => truth(!near(a, b)),
                BinOp::And | BinOp::Or => unreachable!("handled above"),
            };
            finite(v, || format!("{a} {op} {b} is not a finite number"))
        }
        Expr::Ternary { c, t, f } => {
            if is_true(eval_into(c, env, caveats)?) {
                eval_into(t, env, caveats)
            } else {
                eval_into(f, env, caveats)
            }
        }
    }
}

/// What a division by zero multiplies by: `x/0` is `x*1e28`, and `0/0` is 0,
/// as measured (decks `eng_div_zero`, `eng_zero_div_zero` of
/// `scripts/hspice_kit/engines`). The model selector does the same.
const DIVIDE_BY_ZERO: f64 = 1e28;

/// A value is true in `? :`, `&&` and `||` from this absolute size, as
/// measured (deck `eng_tiny_true` of `scripts/hspice_kit/engines`). The
/// model selector does the same. `!x` is true only for 0.
const TRUE_FROM: f64 = 1e-28;

/// Whether `v` is true in `? :`, `&&` and `||`: from [`TRUE_FROM`] on
#[inline]
fn is_true(v: f64) -> bool {
    v.abs() >= TRUE_FROM
}

/// Whether two values count as equal in a comparison. As measured, HSPICE
/// treats two values within a relative 1e-13 as equal, for all six
/// comparisons, with no absolute margin: `1e-300==0` is false (decks `cmp_*`,
/// `eq_edge`). The model selector uses it too.
#[inline]
pub fn near(x: f64, y: f64) -> bool {
    (x - y).abs() <= 1e-13 * x.abs().max(y.abs())
}

/// `x**y` as the HSPICE built-in function table defines it: for x < 0 the
/// integer part of y is used, and 0**y is 0 for every y, also `0**0` and
/// `0**-1` (golden case `ops2`).
fn power(x: f64, y: f64) -> f64 {
    if x < 0.0 {
        x.powf(y.trunc())
    } else if x == 0.0 {
        0.0
    } else {
        x.powf(y)
    }
}

/// `Ok(v)` if `v` is finite, else a [`EvalError::Domain`] error.
fn finite<E: From<EvalError>>(v: f64, msg: impl FnOnce() -> String) -> Result<f64, E> {
    if v.is_finite() {
        Ok(v)
    } else {
        Err(EvalError::Domain(msg()).into())
    }
}

#[cfg(test)]
mod tests {
    use super::{Caveat, EvalError};
    use crate::test_env::{MapEnv, eval_str, val};

    #[test]
    fn user_fn_call() {
        let e = crate::parse("f(2) + 1").unwrap();
        let mut env = MapEnv::new(&[]);
        assert_eq!(crate::eval(&e, &mut env).unwrap(), (21.0, vec![]));
        assert_eq!(env.calls, ["fn:f[2.0]"]);
        // Arguments are evaluated before the call.
        let mut env = MapEnv::new(&[("x", 3.0)]);
        let e = crate::parse("F(x*2)").unwrap();
        assert_eq!(crate::eval(&e, &mut env).unwrap().0, 60.0);
        assert_eq!(env.calls, ["var:x", "fn:f[6.0]"]);
    }

    #[test]
    fn user_fn_hides_builtin() {
        // the environment is asked first; `None` calls the built-in
        let e = crate::parse("max(1, 2)").unwrap();
        let mut env = MapEnv::new(&[]);
        assert_eq!(crate::eval(&e, &mut env).unwrap().0, 2.0);
        assert_eq!(env.calls, ["fn:max[1.0, 2.0]"]);
        // a user `max(a,b) = a+b` hides the built-in (golden
        // `func_shadow_top`)
        struct Sum;
        impl crate::Env for Sum {
            type Error = EvalError;
            fn var(&mut self, name: &str) -> Result<(f64, Vec<Caveat>), EvalError> {
                Err(EvalError::Undefined(name.to_string()))
            }
            fn user_fn(
                &mut self,
                name: &str,
                args: &[f64],
            ) -> Option<Result<(f64, Vec<Caveat>), EvalError>> {
                (name == "max").then(|| Ok((args.iter().sum(), Vec::new())))
            }
        }
        assert_eq!(crate::eval(&e, &mut Sum).unwrap().0, 3.0);
        assert_eq!(
            crate::eval(&crate::parse("min(1, 2)").unwrap(), &mut Sum)
                .unwrap()
                .0,
            1.0
        );
    }

    #[test]
    fn host_failures_pass_through_unchanged() {
        // An environment whose failures are its own type: `bad` fails,
        // `g(x)` fails for x < 0.
        #[derive(Debug, PartialEq)]
        enum Host {
            Own(&'static str),
            Expr(EvalError),
        }
        impl From<EvalError> for Host {
            fn from(err: EvalError) -> Self {
                Host::Expr(err)
            }
        }
        struct Failing;
        impl crate::Env for Failing {
            type Error = Host;
            fn var(&mut self, name: &str) -> Result<(f64, Vec<Caveat>), Host> {
                match name {
                    "bad" => Err(Host::Own("bad")),
                    _ => Ok((1.0, Vec::new())),
                }
            }
            fn user_fn(
                &mut self,
                name: &str,
                args: &[f64],
            ) -> Option<Result<(f64, Vec<Caveat>), Host>> {
                (name == "g").then(|| match args {
                    [x] if *x < 0.0 => Err(Host::Own("g")),
                    _ => Ok((2.0, Vec::new())),
                })
            }
        }
        let eval = |src: &str| crate::eval(&crate::parse(src).unwrap(), &mut Failing);
        // the first failure stops the evaluation, also in the argument of a
        // built-in or a statistical function
        assert_eq!(eval("1 + agauss(bad, 1, 3)"), Err(Host::Own("bad")));
        assert_eq!(eval("max(g(-1), bad)"), Err(Host::Own("g")));
        assert_eq!(eval("bad / 0"), Err(Host::Own("bad")));
        // a failure of the evaluator is turned into the host's type
        assert!(matches!(
            eval("ok * 1e300 * 1e300"),
            Err(Host::Expr(EvalError::Domain(_)))
        ));
        // the side not taken is not evaluated
        assert_eq!(eval("1 ? g(1) : bad"), Ok((2.0, Vec::new())));
    }

    #[test]
    fn unknown_function_is_bad_call() {
        assert!(matches!(eval_str("g(1)", &[]), Err(EvalError::BadCall(_))));
    }

    #[test]
    fn temper_reads_env_and_adds_caveat() {
        let e = crate::parse("temper + 1").unwrap();
        let mut env = MapEnv::new(&[("temper", 25.0)]);
        assert_eq!(
            crate::eval(&e, &mut env).unwrap(),
            (26.0, vec![Caveat::Temper])
        );
        assert_eq!(env.calls, ["var:temper"]);
        // One caveat even if `temper` appears twice.
        let (_, caveats) = eval_str("TEMPER*temper", &[("temper", 25.0)]).unwrap();
        assert_eq!(caveats, [Caveat::Temper]);
    }

    #[test]
    fn caveats_merge_without_duplicates() {
        let (v, caveats) =
            eval_str("agauss(1,0.1,3) + gauss(2,0.1,3) + agauss(3,1,3)", &[]).unwrap();
        assert_eq!(v, 6.0);
        assert_eq!(
            caveats,
            [
                Caveat::StatisticalNominal("agauss".into()),
                Caveat::StatisticalNominal("gauss".into())
            ]
        );
    }

    #[test]
    fn undefined_name_is_reported() {
        assert_eq!(
            eval_str("1 + nope", &[]),
            Err(EvalError::Undefined("nope".into()))
        );
    }

    #[test]
    fn domain_errors_never_give_a_number() {
        for src in ["1e300*1e300", "1e300/1e-300", "1e999"] {
            assert!(
                matches!(eval_str(src, &[]), Err(EvalError::Domain(_))),
                "{src}"
            );
        }
    }

    #[test]
    fn values_from_env_must_be_finite() {
        for bad in [f64::INFINITY, f64::NEG_INFINITY, f64::NAN] {
            for src in ["x", "x > 1", "x == x", "-x", "1 ? x : 0"] {
                assert!(
                    matches!(eval_str(src, &[("x", bad)]), Err(EvalError::Domain(_))),
                    "{src} with x = {bad}"
                );
            }
        }
        // A user function result is checked too: f(x) = 10*x.
        assert!(matches!(
            eval_str("f(1e308)", &[]),
            Err(EvalError::Domain(_))
        ));
    }

    #[test]
    fn zero_base_power_is_zero() {
        // HSPICE gives 0 for every exponent of a zero base, with no error
        // (golden case `ops2`).
        for src in ["0**0", "0^0", "0**-1", "0**0.5", "0**2", "(-0)**-1"] {
            assert_eq!(val(src), 0.0, "{src}");
        }
    }

    #[test]
    fn eng_div_zero() {
        // `x/0` is `x*1e28`, with no error: deck `eng_div_zero` of
        // `scripts/hspice_kit/engines` gives 1e28 for `1/z` with `z=0`
        let z = [("z", 0.0)];
        assert_eq!(eval_str("1/z", &z).unwrap().0, 1e28);
        assert_eq!(val("1/0"), 1e28);
        assert_eq!(val("-2/0"), -2e28);
        assert_eq!(val("1/0 > 1"), 1.0);
        // too large a value is still an error
        assert!(matches!(
            eval_str("1e300/0", &[]),
            Err(EvalError::Domain(_))
        ));
    }

    #[test]
    fn eng_zero_div_zero() {
        // `0/0` is 0 (`0*1e28`): deck `eng_zero_div_zero` gives 0 for `z/z`
        let z = [("z", 0.0)];
        assert_eq!(eval_str("z/z", &z).unwrap().0, 0.0);
    }

    #[test]
    fn eng_tiny_true() {
        // a value is true from an absolute 1e-28: deck `eng_tiny_true` gives
        // 2 for `1e-30 ? 1 : 2`, 1 for `1e-27 ? 1 : 2` and 0 for `1e-30 || z`
        let z = [("z", 0.0)];
        assert_eq!(val("1e-30 ? 1 : 2"), 2.0);
        assert_eq!(val("1e-27 ? 1 : 2"), 1.0);
        assert_eq!(eval_str("1e-30 || z", &z).unwrap().0, 0.0);
        assert_eq!(val("-1e-27 ? 1 : 2"), 1.0);
        assert_eq!(val("1e-28 && 1"), 1.0);
        assert_eq!(val("1e-29 && 1"), 0.0);
        // `!` is true only for 0
        assert_eq!(val("!1e-30"), 0.0);
        assert_eq!(val("!0"), 1.0);
    }

    #[test]
    fn eng_lt_tol() {
        // two values within a relative 1e-13 are equal, also for `<` and
        // `>`: deck `eng_lt_tol` gives 2, 2 and 1
        assert_eq!(val("1 < 1+1e-14 ? 1 : 2"), 2.0);
        assert_eq!(val("1+1e-14 > 1 ? 1 : 2"), 2.0);
        assert_eq!(val("1 == 1+1e-14 ? 1 : 2"), 1.0);
    }

    #[test]
    fn ternary_and_logic_evaluate_only_the_taken_side() {
        assert_eq!(val("1 ? 2 : 1e300*1e300"), 2.0);
        assert_eq!(val("0 ? 1e300*1e300 : 3"), 3.0);
        assert_eq!(val("0 && 1e300*1e300"), 0.0);
        assert_eq!(val("1 || 1e300*1e300"), 1.0);
        assert_eq!(val("2 && 3"), 1.0);
        assert_eq!(val("0 || -2"), 1.0);
    }
}
