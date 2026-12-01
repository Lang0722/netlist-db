//! Readers of HSPICE output files: the `.mc0` variation table, the `.mt0`
//! measure table and the `.sw0` sweep table. They are not netlist parsing:
//! they share only the word parsers `name_str` and `space` with it.
//!
//! Each reader logs its error (as [`crate::ParseError`] does) and returns
//! no detail of it.

mod mc;
mod meas;
mod sweep;

pub use mc::data_mc0_variation_csv;
pub use meas::{Col, MeasCols, data_meas_csv};
pub use sweep::{DataName, DataType, data_sweep};

use crate::{
    parser::{name_str, space},
    span::LocatedSpan,
};
use nom::{IResult, Input as _, Parser, bytes::complete::take_while, error::ErrorKind};

/// The line that starts the table of a `.mc0` or `.mt0` file
const BEGIN_TITLE: &str = ".TITLE";

/// Spaces and line breaks
#[inline]
fn space_newline(i: LocatedSpan) -> IResult<LocatedSpan, LocatedSpan> {
    take_while(|c: char| matches!(c, '\t' | '\r' | ' ' | '\n')).parse_complete(i)
}

/// A plain floating-point number, without scale factors
#[inline]
fn float(i: LocatedSpan) -> IResult<LocatedSpan, f64> {
    // SPICE numbers start with a digit or a dot (after an optional sign); this
    // keeps names such as `nand` or `info` from being read as NaN or infinity
    let digits = i.fragment().trim_start_matches(['+', '-']);
    if !digits.starts_with(|c: char| c.is_ascii_digit() || c == '.') {
        return Err(nom::Err::Error(nom::error::Error::new(i, ErrorKind::Float)));
    }
    match fast_float2::parse_partial(i) {
        Ok((f, pos)) => Ok((i.take_from(pos), f)),
        Err(_) => Err(nom::Err::Error(nom::error::Error::new(i, ErrorKind::Float))),
    }
}
