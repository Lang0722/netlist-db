//! The top level of a netlist: its parameters, its `.option` lines, the
//! `parhier` rule and `temper`.

use super::{
    activate::{Active, in_order},
    lookup::ParHier,
    scope::Scope,
};
use crate::{AST, ast::Value, parser::canonical_cmd};

/// Whether `cmd`, a dot-command as written, is `.temp`
fn is_temp(cmd: &str) -> bool {
    canonical_cmd(&cmd.to_ascii_lowercase()) == "temp"
}

/// The first value of the text after a `.temp`: `75`, `=75`, `'50+25'`, `t`.
/// As measured on HSPICE P-2019.06-SP1-1, a comma also ends a value (`50,75`,
/// `50, 75`, `50,`), and a `$` right after a number starts a comment
/// (`50$room`). The query tool reads `.temp` with this function too.
pub fn first_temp(raw: &str) -> &str {
    let text = raw.trim_start().trim_start_matches('=').trim_start();
    match text.chars().next() {
        Some(q @ ('\'' | '"')) => {
            let close = text[1..].find(q).map_or(text.len(), |n| n + 2);
            &text[..close]
        }
        _ => {
            // (a `$` inside a name is a part of the name)
            let number = text.starts_with(|c: char| c.is_ascii_digit() || ".+-".contains(c));
            let end = |c: char| c.is_whitespace() || c == ',' || (number && c == '$');
            text.split(end).next().unwrap_or_default()
        }
    }
}

impl<'s> AST<'s> {
    /// The parameters of the top level: its `.param` statements and the active
    /// branches of its `.if` blocks, with the `.option parhier` rule. `temper`
    /// is the first `.temp` value, else the last `.option tnom` number, else 25.
    pub fn scope(&self) -> Scope<'static> {
        self.top_level().0
    }

    /// The parameters of the top level, and what its `.if` blocks give
    pub(crate) fn top_level(&self) -> (Scope<'static>, Active<'_, 's>) {
        let mut scope = Scope::new(ParHier::Global);
        scope.set("temper", Ok(25.0));
        scope.define_all(&self.param, &self.param_func);
        // (the top level has nothing above it: its conditions do not depend on
        // `parhier`)
        let mut active = Active::default();
        scope.activate(self, &mut active);
        let options = self.top_options(&active.branches);
        let last = |name: &str| {
            options
                .iter()
                .rev()
                .find(|(k, _)| k.eq_ignore_ascii_case(name))
                .map(|(_, v)| v.as_ref())
        };
        // (`.option parhier` alone means `local`, as measured: deck `oph_flag`)
        let local = match last("parhier") {
            Some(None) => true,
            Some(Some(Value::Expr(e))) => e.eq_ignore_ascii_case("local"),
            _ => false,
        };
        scope.parhier = if local {
            ParHier::Local
        } else {
            ParHier::Global
        };
        let commands = in_order(self, &active.branches, &|a| &a.unknown, &|b| b.unknown_at);
        let temp = commands.iter().find(|u| is_temp(u.cmd));
        let tnom = options
            .iter()
            .rev()
            .find(|(k, v)| k.eq_ignore_ascii_case("tnom") && matches!(v, Some(Value::Num(_))));
        let temper = match (temp, tnom) {
            (Some(u), _) => scope.eval_str(first_temp(u.raw)).ok(),
            (None, Some((_, Some(Value::Num(t))))) => Some(*t),
            _ => None,
        };
        if let Some(temper) = temper {
            scope.set("temper", Ok(temper));
        }
        (scope, active)
    }

    /// The `.option` items of the top level and its active branches `active`,
    /// in netlist order
    pub(crate) fn top_options<'a>(
        &'a self,
        active: &[&'a AST<'s>],
    ) -> Vec<&'a (&'s str, Option<Value<'s>>)> {
        in_order(self, active, &|a| &a.option, &|b| b.option_at)
    }

    /// The value of the `.option` named `name` (the last one, if it is set
    /// several times)
    pub fn option_value(&self, name: &str) -> Option<&Value<'s>> {
        self.option
            .iter()
            .rev()
            .find(|(k, _)| k.eq_ignore_ascii_case(name))
            .and_then(|(_, v)| v.as_ref())
    }
}
