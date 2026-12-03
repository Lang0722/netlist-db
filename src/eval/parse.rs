//! The parser of an expression: HSPICE's syntax, into a tree.

use super::{error::EvalError, limits::MAX_DEPTH, math::Op};
use crate::parser::{is_raw_byte, number_prefix};

/// How deeply an expression nests (`?:`, signs, powers, parentheses): the
/// public [`MAX_DEPTH`]. A run of `+`, `*`, ... is a chain, not a nesting.
const MAX_NESTING: usize = MAX_DEPTH;

/// A parsed expression
#[derive(Debug)]
pub(super) enum Expr {
    Num(f64),
    /// a parameter, lowercase
    Var(String),
    Neg(Box<Expr>),
    Not(Box<Expr>),
    /// operators of one precedence, left to right: a long chain is not a deep tree
    Chain(Box<Expr>, Vec<(Op, Expr)>),
    Cond(Box<Expr>, Box<Expr>, Box<Expr>),
    /// a function call; the name is lowercase
    Call(String, Vec<Expr>),
}

/// `first`, then the operators `rest`
fn chain(first: Expr, rest: Vec<(Op, Expr)>) -> Expr {
    if rest.is_empty() {
        first
    } else {
        Expr::Chain(Box::new(first), rest)
    }
}

/// A recursive-descent parser, by increasing precedence:
/// `?:`, `||`, `&&`, `== !=`, `< <= > >=`, `+ -`, `* /`, unary `- + !`,
/// `** ^`. As in HSPICE, `** ^` associate to the left (`2**3**2` is 64) and bind
/// tighter than a unary minus before them (`-2**2` is -4); a unary minus right
/// after them takes the next operand only (`2**-3**2` is `(2**-3)**2`).
pub(super) struct Parser<'e> {
    s: &'e str,
    pos: usize,
    depth: usize,
}

impl<'e> Parser<'e> {
    pub(super) fn new(s: &'e str) -> Self {
        Self {
            s,
            pos: 0,
            depth: 0,
        }
    }

    pub(super) fn parse(mut self) -> Result<Expr, EvalError> {
        let e = self.ternary()?;
        self.ws();
        if self.pos < self.s.len() {
            return Err(self.error(format!("unexpected `{}`", &self.s[self.pos..])));
        }
        Ok(e)
    }

    /// The error on one line (the text of a value can hold `+` lines)
    fn error(&self, message: String) -> EvalError {
        EvalError::Syntax {
            expr: self.s.trim().replace(['\r', '\n'], " "),
            message: message.replace(['\r', '\n'], " "),
        }
    }

    /// Skip white space, and the `+` of a continuation line
    fn ws(&mut self) {
        let b = self.s.as_bytes();
        let mut line_start = false;
        while let Some(&c) = b.get(self.pos) {
            match c {
                // (quotes only come in the arguments of a call, `agauss(0,0,'2')`)
                b' ' | b'\t' | b'\r' | b'\'' | b'"' => {}
                b'\n' => line_start = true,
                b'+' if line_start => line_start = false,
                _ => break,
            }
            self.pos += 1;
        }
    }

    /// Consume `token` (after white space) if it is next
    fn eat(&mut self, token: &str) -> bool {
        self.ws();
        if self.s[self.pos..].starts_with(token) {
            self.pos += token.len();
            true
        } else {
            false
        }
    }

    /// Whether `token` is next, but not `longer` (e.g. `*` but not `**`)
    fn peek_not(&mut self, token: &str, longer: &str) -> bool {
        self.ws();
        let rest = &self.s[self.pos..];
        rest.starts_with(token) && !rest.starts_with(longer)
    }

    /// Count one more level of nesting
    fn nest(&mut self) -> Result<(), EvalError> {
        self.depth += 1;
        if self.depth > MAX_NESTING {
            return Err(self.error("expression nested too deeply".to_owned()));
        }
        Ok(())
    }

    fn ternary(&mut self) -> Result<Expr, EvalError> {
        self.nest()?;
        let cond = self.or()?;
        let e = if self.eat("?") {
            let a = self.ternary()?;
            if !self.eat(":") {
                return Err(self.error("`?` without `:`".to_owned()));
            }
            let b = self.ternary()?;
            Expr::Cond(Box::new(cond), Box::new(a), Box::new(b))
        } else {
            cond
        };
        self.depth -= 1;
        Ok(e)
    }

    fn binary(
        &mut self,
        ops: &[(&str, &str, Op)],
        next: fn(&mut Self) -> Result<Expr, EvalError>,
    ) -> Result<Expr, EvalError> {
        let first = next(self)?;
        let mut rest = Vec::new();
        'outer: loop {
            for (token, longer, op) in ops {
                if self.peek_not(token, longer) {
                    self.pos += token.len();
                    rest.push((*op, next(self)?));
                    continue 'outer;
                }
            }
            return Ok(chain(first, rest));
        }
    }

    fn or(&mut self) -> Result<Expr, EvalError> {
        self.binary(&[("||", "|||", Op::Or)], Self::and)
    }
    fn and(&mut self) -> Result<Expr, EvalError> {
        self.binary(&[("&&", "&&&", Op::And)], Self::equality)
    }
    fn equality(&mut self) -> Result<Expr, EvalError> {
        self.binary(
            &[("==", "===", Op::Eq), ("!=", "!==", Op::Ne)],
            Self::relational,
        )
    }
    fn relational(&mut self) -> Result<Expr, EvalError> {
        self.binary(
            &[
                ("<=", "<==", Op::Le),
                (">=", ">==", Op::Ge),
                ("<", "<=", Op::Lt),
                (">", ">=", Op::Gt),
            ],
            Self::additive,
        )
    }
    fn additive(&mut self) -> Result<Expr, EvalError> {
        // (`a--b` is a binary sign and the sign of `b`, as measured; three signs stop)
        self.binary(
            &[("+", "+++", Op::Add), ("-", "---", Op::Sub)],
            Self::multiplicative,
        )
    }
    fn multiplicative(&mut self) -> Result<Expr, EvalError> {
        self.binary(&[("*", "**", Op::Mul), ("/", "//", Op::Div)], Self::unary)
    }

    fn unary(&mut self) -> Result<Expr, EvalError> {
        self.nest()?;
        let e = if self.eat("-") {
            Expr::Neg(Box::new(self.unary()?))
        } else if self.eat("+") {
            self.unary()?
        } else if self.peek_not("!", "!=") {
            self.pos += 1;
            Expr::Not(Box::new(self.unary()?))
        } else {
            self.power()?
        };
        self.depth -= 1;
        Ok(e)
    }

    fn power(&mut self) -> Result<Expr, EvalError> {
        let base = self.primary()?;
        let mut rest = Vec::new();
        while self.eat("**") || self.eat("^") {
            rest.push((Op::Pow, self.exponent()?));
        }
        Ok(chain(base, rest))
    }

    fn exponent(&mut self) -> Result<Expr, EvalError> {
        self.nest()?;
        let e = if self.eat("-") {
            Expr::Neg(Box::new(self.exponent()?))
        } else if self.eat("+") {
            self.exponent()?
        } else if self.peek_not("!", "!=") {
            self.pos += 1;
            Expr::Not(Box::new(self.exponent()?))
        } else {
            self.primary()?
        };
        self.depth -= 1;
        Ok(e)
    }

    fn primary(&mut self) -> Result<Expr, EvalError> {
        self.ws();
        let rest = &self.s[self.pos..];
        let Some(c) = rest.chars().next() else {
            return Err(self.error("missing value".to_owned()));
        };
        if c == '(' {
            self.pos += 1;
            let e = self.ternary()?;
            if !self.eat(")") {
                return Err(self.error("`(` without `)`".to_owned()));
            }
            return Ok(e);
        }
        if c.is_ascii_digit() || c == '.' {
            let Some((v, len)) = number_prefix(rest) else {
                return Err(self.error(format!("bad number `{rest}`")));
            };
            self.pos += len;
            return Ok(Expr::Num(v));
        }
        if c.is_alphabetic() || c == '_' || is_raw_byte(c) {
            let len = rest
                .find(|c: char| !(c.is_alphanumeric() || "_.$".contains(c) || is_raw_byte(c)))
                .unwrap_or(rest.len());
            let name = rest[..len].to_ascii_lowercase();
            self.pos += len;
            if self.eat("(") {
                let mut args = Vec::new();
                if !self.eat(")") {
                    loop {
                        args.push(self.ternary()?);
                        if self.eat(")") {
                            break;
                        }
                        if !self.eat(",") {
                            return Err(self.error(format!("bad arguments of `{name}`")));
                        }
                    }
                }
                return Ok(Expr::Call(name, args));
            }
            return Ok(Expr::Var(name));
        }
        Err(self.error(format!("unexpected `{c}`")))
    }
}
