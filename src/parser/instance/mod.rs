//! Element lines: R, C, L, V, I, M, Q, D, X, E, F, G, H and K. This module
//! reads the name of the element and hands the rest of the line to the
//! reader of its family.
mod bjt_diode;
mod controlled;
mod independent;
mod mosfet;
mod mutual;
mod rcl;
mod shared;
mod split_model;
mod subckt;

use super::tokens::{conditional_operator_at, name_char, ports_params, span_text};
use crate::{
    ast::{KeyValueBuilder, ValueBuilder},
    err::{Failure, ParseErrorInner},
    instance::{ControlledKind, InstanceBuilder, InstanceCtxBuilder, SourceBuilder, plain_word},
    span::{LocatedSpan, Span},
};
use nom::error::ErrorKind;

pub(super) use controlled::unsupported_controlled_form;

/// One element line. A line that does not have the form of its element
/// gives an error in plain words (`ParseErrorInner::NodeCount`, …).
#[inline]
pub(super) fn instance(i: LocatedSpan) -> Result<(LocatedSpan, InstanceBuilder), Failure> {
    let start = i;
    let (i, (first_char, name)) = name_char(i)?;
    // element names start with a letter: anything else is not an element
    if !first_char.is_ascii_alphabetic() {
        return Err(ParseErrorInner::Nom(ErrorKind::Alpha).into());
    }
    let (i, mut ctx) = match first_char.to_ascii_lowercase() {
        b'r' => rcl::resistor(i)?,
        b'c' => rcl::capacitor(i)?,
        b'l' => rcl::inductor(i)?,
        b'v' => independent::voltage(i)?,
        b'i' => independent::current(i)?,
        b'm' => mosfet::mosfet(i)?,
        b'q' => bjt_diode::bjt(i)?,
        b'd' => bjt_diode::diode(i)?,
        b'x' => subckt::subckt_call(i)?,
        b'e' => controlled::controlled(i, ControlledKind::E)?,
        b'f' => controlled::controlled(i, ControlledKind::F)?,
        b'g' => controlled::controlled(i, ControlledKind::G)?,
        b'h' => controlled::controlled(i, ControlledKind::H)?,
        b'k' => mutual::mutual_inductor(i)?,
        r#type => {
            let (i, (nodes, params)) = ports_params(i)?;
            (
                i,
                InstanceCtxBuilder::Unknown {
                    r#type,
                    nodes,
                    params,
                },
            )
        }
    };
    no_conditionals(start, &mut ctx)?;
    Ok((i, InstanceBuilder { name, ctx }))
}

/// The values of an element line other than `X` that are conditional
/// values without quotes (`r=a<b?1k:2k`): HSPICE reads such a value as one
/// word there. A word that starts with a number is that number (`w=2<3` is
/// 2, see [`plain_word`]), and any other word makes the line an error
/// (the module doc of `tokens::values`, "Element lines"). `src` is the
/// text of the line.
fn no_conditionals(src: LocatedSpan, ctx: &mut InstanceCtxBuilder) -> Result<(), Failure> {
    use InstanceCtxBuilder as C;
    let check = |v: &mut ValueBuilder| -> Result<(), Failure> {
        let ValueBuilder::Expr(sp) = *v else {
            return Ok(());
        };
        let text = span_text(src, sp);
        let Some(at) = conditional_operator_at(text) else {
            return Ok(());
        };
        let before = &src.fragment()[..sp.start - src.location_offset()];
        if before.ends_with(['\'', '"']) {
            return Ok(());
        }
        match plain_word(text) {
            Some(number) => *v = ValueBuilder::Num(number),
            None => {
                let word = Span::new(sp.start + at, sp.end(), sp.line_num.get());
                return Err(Failure::at_word(ParseErrorInner::TrailingText, word));
            }
        }
        Ok(())
    };
    let (params, more): (_, [Option<&mut ValueBuilder>; 3]) = match ctx {
        C::Resistor(r) | C::Capacitor(r) | C::Inductor(r) => {
            (&mut r.params, [r.value.as_mut(), None, None])
        }
        C::Voltage(v) => source_values(&mut v.source),
        C::Current(c) => source_values(&mut c.source),
        C::MOSFET(m) => (&mut m.params, [None, None, None]),
        C::BJT(b) => (&mut b.params, [None, None, None]),
        C::Diode(d) => (&mut d.params, [None, None, None]),
        C::ControlledSource(e) => (&mut e.params, [None, None, None]),
        C::MutualInductor(k) => (&mut k.params, [Some(&mut k.coupling), None, None]),
        C::Unknown { params, .. } => (params, [None, None, None]),
        C::Subckt(_) => return Ok(()),
    };
    for kv in params {
        check(&mut kv.v)?;
    }
    more.into_iter().flatten().try_for_each(check)
}

/// The `key=value` parameters of the source `s` of a V or I line, and its
/// DC and AC values, which a `DC=` or an `AC=` gives
fn source_values(
    s: &mut SourceBuilder,
) -> (&mut Vec<KeyValueBuilder>, [Option<&mut ValueBuilder>; 3]) {
    fn value(v: &mut Option<(Span, ValueBuilder)>) -> Option<&mut ValueBuilder> {
        v.as_mut().map(|(_, v)| v)
    }
    let more = [
        value(&mut s.dc),
        value(&mut s.ac_mag),
        value(&mut s.ac_phase),
    ];
    (&mut s.params, more)
}

#[cfg(test)]
mod tests;
