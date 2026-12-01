//! The circuit temperature (`temper`) and TNOM, as the resolver reads
//! them: the first `.temp` value of the first run, else the last `.option
//! tnom` number, else 25.

use super::{Resolver, Statistical};
use crate::{
    Netlist,
    api::{ChainStep, StepKind},
    model::ParamDef,
    params::{
        fail::Fail,
        graph::{Frame, Val},
        reasons::{self, TEMP_USES_TEMPER, TEMPER_DEFAULT_STEP},
        scope::Text,
    },
};

impl<'n> Resolver<'n> {
    /// The circuit temperature: the first `.temp` value of the first run,
    /// else the last `.option tnom` number, else 25 (golden `temper`,
    /// `temper_default`).
    pub(in crate::params) fn temperature(&mut self) -> Val {
        if let Some(t) = &self.memo.temp {
            return t.memoized();
        }
        let net = self.net;
        // a `.temp` value that uses `temper` gets this
        let uses_temper = Fail::Reason(TEMP_USES_TEMPER.to_owned());
        self.memo.temp = Some(Val::plain(Err(uses_temper)));
        let temps: Vec<&ParamDef> = net.temps.iter().filter(|p| p.alter.is_none()).collect();
        let builtin = |text: String, value: Option<f64>, loc| ChainStep {
            kind: StepKind::Builtin,
            scope: String::new(),
            name: "temper".to_owned(),
            text,
            value,
            loc,
        };
        // a `.temp` line of an `.alter` block sets the temperature of the
        // later runs; a `.dc temp` sweeps it
        let mut altered = net.temp_alter_caveats();
        for t in ["temp", "temper"] {
            if let Some(sym) = net.syms.get(t) {
                altered.extend(net.swept_caveats(sym));
            }
        }
        let (value, step, frame) = match temps.first() {
            // As measured, with no `.temp` HSPICE runs at TNOM: `.option
            // tnom=27` gives temp=27 (decks `t_tnom_op`, `p_option_tnom`)
            None => match self.tnom_option() {
                Some(p) => {
                    let step = builtin(net.param_shown(p), p.num, Some(net.loc(p.loc)));
                    let value = Ok(p.num.expect("a number"));
                    (value, step, Frame::with_caveats(altered))
                }
                None => {
                    let step = builtin(TEMPER_DEFAULT_STEP.to_owned(), Some(25.0), None);
                    (Ok(25.0), step, Frame::with_caveats(altered))
                }
            },
            Some(&p) => {
                let (value, mut frame) = self.eval_param(p, 0, Statistical::Allowed, Text::Body);
                if temps.len() > 1 || more_on_line(net, p) {
                    frame
                        .caveats
                        .push(reasons::more_temperatures(&net.loc_string(p.loc)));
                }
                frame.caveats.extend(altered);
                let shown = value.as_ref().ok().copied();
                let step = builtin(net.param_shown(p), shown, Some(net.loc(p.loc)));
                (value, step, frame)
            }
        };
        let taint = frame.taint;
        let v = Val {
            value,
            node: Some(self.graph.add(step, frame)),
            taint,
        };
        self.memo.temp = Some(v.memoized());
        v
    }

    /// The `.option tnom` of TNOM (see `Netlist::tnom`): also the
    /// temperature when the first run has no `.temp` line.
    pub(super) fn tnom_option(&self) -> Option<&'n ParamDef> {
        self.net.tnom.as_ref()
    }

    /// TNOM: the value of `tnom_option`, else 25.
    pub(in crate::params) fn tnom(&self) -> f64 {
        self.tnom_option().and_then(|p| p.num).unwrap_or(25.0)
    }
}

/// The `.temp` line of `p` has more text after its first value (a list of
/// temperatures).
fn more_on_line(net: &Netlist, p: &ParamDef) -> bool {
    let Some(t) = p.text else { return false };
    let text = &net.files[t.file as usize].text;
    let rest = &text[t.end as usize..];
    let line = rest.split('\n').next().unwrap_or("");
    let line = line.split('$').next().unwrap_or("");
    // a comma at the end gives no second value (deck `t_comma_end`)
    let line = line.trim().trim_start_matches('\'').trim();
    !line.trim_start_matches(',').trim().is_empty()
}
