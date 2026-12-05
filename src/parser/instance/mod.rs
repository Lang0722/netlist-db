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

use super::tokens::{name_char, ports_params};
use crate::{
    err::{Failure, ParseErrorInner},
    instance::{ControlledKind, InstanceBuilder, InstanceCtxBuilder},
    span::LocatedSpan,
};
use nom::error::ErrorKind;

pub(super) use controlled::unsupported_controlled_form;

/// One element line. A line that does not have the form of its element
/// gives an error in plain words (`ParseErrorInner::NodeCount`, …).
#[inline]
pub(super) fn instance(i: LocatedSpan) -> Result<(LocatedSpan, InstanceBuilder), Failure> {
    let (i, (first_char, name)) = name_char(i)?;
    // element names start with a letter: anything else is not an element
    if !first_char.is_ascii_alphabetic() {
        return Err(ParseErrorInner::Nom(ErrorKind::Alpha).into());
    }
    let (i, ctx) = match first_char.to_ascii_lowercase() {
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
    Ok((i, InstanceBuilder { name, ctx }))
}

#[cfg(test)]
mod tests;
