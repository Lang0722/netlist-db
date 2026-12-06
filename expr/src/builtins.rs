//! HSPICE built-in functions.
//!
//! Semantics follow the HSPICE built-in function table: `sqrt`, `log`,
//! `log10` and `db` use |x| and keep the sign of x, and read |x| from 1e-28
//! on (`log(0)` is the logarithm of 1e-28); `pow(x,y)` uses the
//! integer part of y; `pwr(x,y)` is |x|**y with the sign of x; both are 0
//! for a zero base; `nint` rounds
//! to the nearest integer (`nint(2.5)` = 3); `db(x)` is 20*log10(x); the
//! trigonometric and hyperbolic functions use radians; `asin` and `acos`
//! out of range give 0 with a caveat; `exp`, `sinh` and
//! `cosh` read their argument up to 80 at both ends. The statistical
//! functions return their nominal (first) argument, as `.op` without Monte
//! Carlo does. Golden cases `funcs`, `funcs_neg` and `funcs_extra` check
//! these against HSPICE. `ln`, `trunc`, `round` (half away from zero),
//! `fmod`, `atan2`, `hypot`, `asinh`, `acosh`, `atanh` and `limit` give the
//! values that HSPICE P-2019.06 gives in a `.param`.

use crate::error::{Caveat, EvalError};

/// The names of the built-in functions, lowercase.
pub(crate) const NAMES: [&str; 39] = [
    "sqrt", "log", "ln", "log10", "exp", "abs", "db", "int", "trunc", "nint", "round", "floor",
    "ceil", "sin", "cos", "tan", "asin", "acos", "atan", "atan2", "sinh", "cosh", "tanh", "asinh",
    "acosh", "atanh", "sgn", "pow", "pwr", "sign", "fmod", "hypot", "min", "max", "agauss",
    "gauss", "aunif", "unif", "limit",
];

/// `name` (any letter case) is a built-in function. A `.param` function
/// with such a name can hide it (see [`crate::Env::user_fn`]).
pub fn is_builtin(name: &str) -> bool {
    NAMES.iter().any(|n| n.eq_ignore_ascii_case(name))
}

/// Calls built-in `name` (lowercase) with evaluated `args`.
/// Returns `None` when `name` is not a built-in. The caller rejects a
/// result that is not finite.
pub(crate) fn call(name: &str, args: &[f64]) -> Option<Result<(f64, Option<Caveat>), EvalError>> {
    let signed = |x: f64, f: fn(f64) -> f64| x.signum() * f(x.abs());
    let v = match name {
        "sqrt" => one(name, args, |x| signed(x, f64::sqrt)),
        "log" | "ln" => one(name, args, |x| signed_log(x, f64::ln)),
        "log10" => one(name, args, |x| signed_log(x, f64::log10)),
        "exp" => one(name, args, limited_exp),
        "abs" => one(name, args, f64::abs),
        "db" => one(name, args, |x| 20.0 * signed_log(x, f64::log10)),
        "int" | "trunc" => one(name, args, f64::trunc),
        "nint" | "round" => one(name, args, f64::round),
        "floor" => one(name, args, f64::floor),
        "ceil" => one(name, args, f64::ceil),
        "sin" => one(name, args, f64::sin),
        "cos" => one(name, args, f64::cos),
        "tan" => one(name, args, f64::tan),
        "asin" => return Some(in_range(name, args, f64::asin)),
        "acos" => return Some(in_range(name, args, f64::acos)),
        "atan" => one(name, args, f64::atan),
        "atan2" => two(name, args, f64::atan2),
        "sinh" => one(name, args, |x| (limited_exp(x) - limited_exp(-x)) / 2.0),
        "cosh" => one(name, args, |x| (limited_exp(x) + limited_exp(-x)) / 2.0),
        "tanh" => one(name, args, f64::tanh),
        "asinh" => one(name, args, f64::asinh),
        "acosh" => one(name, args, f64::acosh),
        "atanh" => one(name, args, f64::atanh),
        "sgn" => one(name, args, |x| if x == 0.0 { 0.0 } else { x.signum() }),
        // (both 0 for a zero base, as measured: decks `eng_pow_zero`,
        // `eng_pow_zero_neg`)
        "pow" => two(name, args, |x, y| zero_base(x, || x.powf(y.trunc()))),
        "pwr" => two(name, args, |x, y| {
            zero_base(x, || x.signum() * x.abs().powf(y))
        }),
        "sign" => two(name, args, |x, y| if y < 0.0 { -x.abs() } else { x.abs() }),
        "fmod" => two(name, args, |x, y| x % y),
        "hypot" => two(name, args, f64::hypot),
        "min" => two(name, args, f64::min),
        "max" => two(name, args, f64::max),
        // (nominal, abs or rel variation, sigma [, multiplier])
        "agauss" | "gauss" => return Some(statistical(name, args, 3, 4)),
        // (nominal, abs or rel variation [, multiplier])
        "aunif" | "unif" => return Some(statistical(name, args, 2, 3)),
        // (nominal, variation)
        "limit" => return Some(statistical(name, args, 2, 2)),
        _ => return None,
    };
    Some(v.map(|v| (v, None)))
}

/// `exp`, `sinh` and `cosh` read their argument up to this size, at both
/// ends, as measured (decks `eng_exp_large`, `eng_exp_huge` of
/// `scripts/hspice_kit/engines`). The model selector does the same.
const EXP_LIMIT: f64 = 80.0;

/// `exp`, as HSPICE computes it: its argument stops at [`EXP_LIMIT`]
fn limited_exp(x: f64) -> f64 {
    x.clamp(-EXP_LIMIT, EXP_LIMIT).exp()
}

/// A logarithm reads a smaller size as this one, as measured (decks
/// `eng_log_zero`, `eng_db_zero`). The model selector does the same.
const LOG_FROM: f64 = 1e-28;

/// A logarithm of `|x|`, from [`LOG_FROM`] on, with the negative of the
/// result for `x < 0`
fn signed_log(x: f64, log: fn(f64) -> f64) -> f64 {
    let y = log(x.abs().max(LOG_FROM));
    if x < 0.0 { -y } else { y }
}

/// 0 for a zero base `x`, else `f()`: `pow(0,y)` and `pwr(0,y)` are 0 for
/// every `y`, also 0 and -1, as for `**` (golden `ops2`). The model
/// selector does the same.
fn zero_base(x: f64, f: impl FnOnce() -> f64) -> f64 {
    if x == 0.0 { 0.0 } else { f() }
}

fn arity(name: &str, args: &[f64], min: usize, max: usize) -> Result<(), EvalError> {
    if (min..=max).contains(&args.len()) {
        return Ok(());
    }
    let want = if min == max {
        min.to_string()
    } else {
        format!("{min} to {max}")
    };
    Err(EvalError::BadCall(format!(
        "{name}() takes {want} arguments, got {}",
        args.len()
    )))
}

fn one(name: &str, args: &[f64], f: impl Fn(f64) -> f64) -> Result<f64, EvalError> {
    arity(name, args, 1, 1).map(|()| f(args[0]))
}

fn two(name: &str, args: &[f64], f: impl Fn(f64, f64) -> f64) -> Result<f64, EvalError> {
    arity(name, args, 2, 2).map(|()| f(args[0], args[1]))
}

/// `asin` or `acos` (`f`): 0 with the caveat [`Caveat::ResetToZero`] for
/// an argument out of -1 to 1, as HSPICE gives it with a warning (decks
/// `eng_asin_range`, `eng_acos_range`). The model selector gives 0 too.
fn in_range(
    name: &str,
    args: &[f64],
    f: fn(f64) -> f64,
) -> Result<(f64, Option<Caveat>), EvalError> {
    arity(name, args, 1, 1)?;
    let x = args[0];
    if x.abs() > 1.0 {
        let caveat = Caveat::ResetToZero {
            function: name.to_string(),
            argument: x,
        };
        return Ok((0.0, Some(caveat)));
    }
    Ok((f(x), None))
}

fn statistical(
    name: &str,
    args: &[f64],
    min: usize,
    max: usize,
) -> Result<(f64, Option<Caveat>), EvalError> {
    arity(name, args, min, max)?;
    Ok((args[0], Some(Caveat::StatisticalNominal(name.to_string()))))
}

#[cfg(test)]
mod tests {
    use crate::Caveat;
    use crate::EvalError;
    use crate::test_env::{close, eval_str, val};

    #[test]
    fn builtins() {
        assert_eq!(val("sqrt(4)"), 2.0);
        assert_eq!(val("pow(2,3)"), 8.0);
        assert_eq!(val("pwr(-2,2)"), -4.0);
        let (v, _) = eval_str("log(e)", &[("e", std::f64::consts::E)]).unwrap();
        assert!(close(v, 1.0), "{v}");
        assert!(close(val("log10(100)"), 2.0));
        assert_eq!(val("exp(0)"), 1.0);
        assert_eq!(val("abs(-1)"), 1.0);
        assert_eq!(val("min(1,2)"), 1.0);
        assert_eq!(val("max(1,2)"), 2.0);
        assert_eq!(val("int(2.7)"), 2.0);
        assert_eq!(val("sgn(-3)"), -1.0);
        assert_eq!(val("sign(3,-1)"), -3.0);
        for f in ["agauss", "gauss"] {
            let got = eval_str(&format!("{f}(1k,0.1k,3)"), &[]).unwrap();
            assert_eq!(got, (1000.0, vec![Caveat::StatisticalNominal(f.into())]));
        }
        for f in ["aunif", "unif"] {
            let got = eval_str(&format!("{f}(1k,0.1k)"), &[]).unwrap();
            assert_eq!(got, (1000.0, vec![Caveat::StatisticalNominal(f.into())]));
        }
    }

    #[test]
    fn builtin_hspice_sign_rules() {
        // HSPICE: sqrt, log and log10 work on |x| and keep the sign of x.
        assert_eq!(val("sqrt(-4)"), -2.0);
        assert!(close(val("log10(-100)"), -2.0));
        assert_eq!(val("log(-1)"), 0.0);
        // pow uses the integer part of the exponent.
        assert_eq!(val("pow(2,3.9)"), 8.0);
        assert_eq!(val("pow(-2,3)"), -8.0);
        // pwr: |x|**y with the sign of x.
        assert!(close(val("pwr(-4,0.5)"), -2.0));
        assert_eq!(val("pwr(4,0.5)"), 2.0);
        // `**` with a negative base uses the integer part of the exponent.
        assert_eq!(val("(-2)**2.5"), 4.0);
        assert_eq!(val("0**2"), 0.0);
        assert!(close(val("4**0.5"), 2.0));
        assert_eq!(val("int(-2.7)"), -2.0);
        assert_eq!(val("sgn(0)"), 0.0);
        assert_eq!(val("sgn(5)"), 1.0);
        assert_eq!(val("sign(-3,2)"), 3.0);
        assert_eq!(val("ABS(-1)"), 1.0);
        let (v, caveats) = eval_str("agauss(1k,0.1k,3,2)", &[]).unwrap();
        assert_eq!((v, caveats.len()), (1000.0, 1));
    }

    #[test]
    #[allow(
        clippy::approx_constant,
        reason = "values as the HSPICE listing prints them"
    )]
    fn golden_funcs_values() {
        // Deck text and resistor values from HSPICE P-2019.06: golden cases
        // `funcs`, `funcs_neg` and `funcs_extra`. The listing prints 4
        // decimals, so a value matches when it is within half a unit of the
        // last printed digit.
        let cases: &[(&str, f64)] = &[
            // funcs (`f(2,3)` needs a two-argument user function: not here)
            ("sqrt(4)", 2.0),
            ("pow(2,3)", 8.0),
            ("10+pow(-2,3)", 2.0),
            ("pow(2,0.5)", 1.0),
            ("pow(2,2.7)", 4.0),
            ("10+pwr(-2,2)", 6.0),
            ("10+pwr(-2,0.5)", 8.5858),
            ("log(100)", 4.6052),
            ("log10(100)", 2.0),
            ("exp(0)", 1.0),
            ("exp(1)", 2.7183),
            ("abs(-1)", 1.0),
            ("min(1,2)", 1.0),
            ("max(1,2)", 2.0),
            ("int(2.7)", 2.0),
            ("10+int(-2.7)", 8.0),
            ("10+sgn(-3)", 9.0),
            ("10+sign(3,-1)", 7.0),
            // funcs_neg
            ("10+sqrt(-4)", 8.0),
            ("10+log(-100)", 5.3948),
            ("10+log10(-100)", 8.0),
            // funcs_extra
            ("nint(2.5)", 3.0),
            ("floor(2.7)", 2.0),
            ("ceil(2.2)", 3.0),
            ("10+sin(1)", 10.8415),
            ("10+cos(1)", 10.5403),
            ("10+tan(1)", 11.5574),
            ("10+asin(0.5)", 10.5236),
            ("10+acos(0.5)", 11.0472),
            ("10+atan(1)", 10.7854),
            ("10+sinh(1)", 11.1752),
            ("10+cosh(1)", 11.5431),
            ("10+tanh(1)", 10.7616),
            ("10+db(10)", 30.0),
        ];
        for &(src, want) in cases {
            let got = val(src);
            assert!((got - want).abs() <= 5e-5, "{src}: got {got}, want {want}");
        }
    }

    #[test]
    fn builtin_extra_rules() {
        // Exact integer results (golden `funcs_extra`).
        assert_eq!(val("nint(2.5)"), 3.0);
        assert_eq!(val("floor(2.7)"), 2.0);
        assert_eq!(val("ceil(2.2)"), 3.0);
        assert_eq!(val("db(10)"), 20.0);
        // Not in the golden data. nint rounds half away from zero; floor and
        // ceil are the usual ones.
        assert_eq!(val("nint(-2.5)"), -3.0);
        assert_eq!(val("nint(2.4)"), 2.0);
        assert_eq!(val("floor(-2.7)"), -3.0);
        assert_eq!(val("ceil(-2.2)"), -2.0);
        // db, like log10 (golden `funcs_neg`), works on |x| and keeps the
        // sign of x, as the HSPICE built-in function table states.
        assert_eq!(val("db(-10)"), -20.0);
        assert!(close(val("db(0.1)"), -20.0));
        assert!(close(val("sin(0)"), 0.0));
        assert!(close(val("COSH(0)"), 1.0));
    }

    #[test]
    fn builtins_measured_on_hspice() {
        // `.meas` of `.param x='f(...)'` on HSPICE P-2019.06, 11 digits
        let cases: &[(&str, f64)] = &[
            ("ln(2)", 6.9314718056e-01),
            ("trunc(2.7)", 2.0),
            ("round(2.5)", 3.0),
            ("round(-2.5)", -3.0),
            ("fmod(5,3)", 2.0),
            ("atan2(1,1)", 7.8539816340e-01),
            ("hypot(3,4)", 5.0),
            ("asinh(1)", 8.8137358702e-01),
            ("acosh(2)", 1.3169578969e+00),
            ("atanh(0.5)", 5.4930614433e-01),
        ];
        for &(src, want) in cases {
            let got = val(src);
            assert!(
                (got - want).abs() <= 1e-10 * want.abs(),
                "{src}: got {got}, want {want}"
            );
        }
        // `limit` gives its nominal value, as the other statistical functions
        let got = eval_str("limit(1,0.1)", &[]).unwrap();
        assert_eq!(got, (1.0, vec![Caveat::StatisticalNominal("limit".into())]));
    }

    #[test]
    fn builtin_arity_is_checked() {
        for src in [
            "sqrt()",
            "sqrt(1,2)",
            "max(1)",
            "max(1,2,3)",
            "agauss(1,2)",
            "unif(1)",
            "sign(1)",
            "nint()",
            "floor(1,2)",
            "db()",
            "tanh(1,2)",
        ] {
            assert!(
                matches!(eval_str(src, &[]), Err(EvalError::BadCall(_))),
                "{src}"
            );
        }
    }

    #[test]
    fn names_are_the_builtins() {
        for name in super::NAMES {
            let args = [1.0, 1.0, 1.0];
            let arity = (1..=3).find(|&n| super::call(name, &args[..n]).is_some_and(|r| r.is_ok()));
            assert!(arity.is_some(), "{name} is not callable");
            assert!(super::is_builtin(&name.to_ascii_uppercase()), "{name}");
        }
        for name in ["f", "maxx", "temper", "v", "i"] {
            assert!(!super::is_builtin(name), "{name}");
            assert!(super::call(name, &[1.0]).is_none(), "{name}");
        }
        // the other direction: every name that an arm of `call` matches is
        // in `NAMES` (read from the source of `call`), so a new arm without
        // a `NAMES` entry fails here
        let src = include_str!("builtins.rs");
        let start = src.find("pub(crate) fn call(").unwrap();
        let end = start + src[start..].find("_ => return None,").unwrap();
        let mut arms: Vec<&str> = src[start..end]
            .lines()
            .map(str::trim)
            .filter(|l| l.starts_with('"'))
            .filter_map(|l| l.split("=>").next())
            .flat_map(|pat| pat.split('|'))
            .map(|n| n.trim().trim_matches('"'))
            .collect();
        arms.sort_unstable();
        let mut names = super::NAMES.to_vec();
        names.sort_unstable();
        assert_eq!(arms, names);
    }

    #[test]
    fn eng_exp_large() {
        // `exp(100)/1e40` and `cosh(100)/1e40` give 5.5406u and 2.7703u in
        // deck `eng_exp_large`: the argument stops at 80
        let near = |src: &str, want: f64| {
            let got = val(src);
            assert!(
                (got - want).abs() <= 5e-5 * want,
                "{src}: got {got}, want {want}"
            );
        };
        near("exp(100)/1e40", 5.5406e-6);
        near("cosh(100)/1e40", 2.7703e-6);
        near("sinh(100)/1e40", 2.7703e-6);
        assert_eq!(val("exp(100)"), 80f64.exp());
        assert_eq!(val("exp(-100)"), (-80f64).exp());
        assert!(close(val("exp(1)"), std::f64::consts::E));
    }

    #[test]
    fn eng_exp_huge() {
        // `exp(1000)` is `exp(80)`, 5.540e34 in deck `eng_exp_huge`, with no
        // error
        assert_eq!(val("exp(1000)"), 80f64.exp());
        assert!((val("exp(1000)") - 5.540e34).abs() <= 1e31);
    }

    #[test]
    fn eng_asin_range() {
        // `asin(2)` is 0, with the warning "Reset value of asin(  2.00) to
        // zero": deck `eng_asin_range`
        let reset = |function: &str, argument: f64| Caveat::ResetToZero {
            function: function.into(),
            argument,
        };
        assert_eq!(
            eval_str("asin(2)", &[]),
            Ok((0.0, vec![reset("asin", 2.0)]))
        );
        assert_eq!(
            eval_str("10+asin(-1.5)", &[]),
            Ok((10.0, vec![reset("asin", -1.5)]))
        );
        // in range: the value, with no caveat
        let (v, caveats) = eval_str("asin(1)", &[]).unwrap();
        assert!(close(v, std::f64::consts::FRAC_PI_2) && caveats.is_empty());
    }

    #[test]
    fn eng_acos_range() {
        // `acos(-2)` is 0, with the same warning: deck `eng_acos_range`
        let reset = Caveat::ResetToZero {
            function: "acos".into(),
            argument: -2.0,
        };
        assert_eq!(eval_str("acos(-2)", &[]), Ok((0.0, vec![reset])));
        let (v, caveats) = eval_str("acos(-1)", &[]).unwrap();
        assert!(close(v, std::f64::consts::PI) && caveats.is_empty());
    }

    #[test]
    fn eng_pow_zero() {
        // a zero base gives 0: deck `eng_pow_zero` gives 0 for `pow(z,0)`,
        // `pow(z,2)` and `pwr(z,0)` with `z=0`
        let z = [("z", 0.0)];
        for src in [
            "pow(z,0)",
            "pow(z,2)",
            "pwr(z,0)",
            "pwr(z,0.5)",
            "pwr(-z,0)",
        ] {
            assert_eq!(eval_str(src, &z).unwrap().0, 0.0, "{src}");
        }
    }

    #[test]
    fn eng_pow_zero_neg() {
        // also for a negative exponent, with no error: deck
        // `eng_pow_zero_neg` gives 0 for `pow(z,-1)`
        let z = [("z", 0.0)];
        for src in ["pow(z,-1)", "pwr(z,-1)", "pow(z,-0.5)"] {
            assert_eq!(eval_str(src, &z).unwrap().0, 0.0, "{src}");
        }
    }

    #[test]
    fn eng_log_zero() {
        // `log(0)` is the logarithm of 1e-28: -64.4724 in deck
        // `eng_log_zero`, with no error
        let z = [("z", 0.0)];
        let got = eval_str("log(z)", &z).unwrap().0;
        assert!((got + 64.4724).abs() <= 5e-5, "{got}");
        assert_eq!(got, 1e-28f64.ln());
        assert_eq!(val("ln(0)"), 1e-28f64.ln());
        assert!(close(val("log10(0)"), -28.0));
        assert!(close(val("log10(1e-30)"), -28.0));
        assert!(close(val("log10(-1e-30)"), 28.0));
    }

    #[test]
    fn eng_db_zero() {
        // `db(0)` is -560 (20 times the `log10` of 1e-28) in deck
        // `eng_db_zero`
        let z = [("z", 0.0)];
        assert!(close(eval_str("db(z)", &z).unwrap().0, -560.0));
    }

    #[test]
    fn statistical_arguments_must_resolve() {
        assert_eq!(
            eval_str("agauss(1, sig, 3)", &[]),
            Err(EvalError::Undefined("sig".into()))
        );
    }
}
