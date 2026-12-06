//! The terminal of a device that a DSPF pin name names: HSPICE's default
//! rule of `.option BA_TERMINAL` (HSPICE User Guide B-2008.09, "Post-Layout
//! Back-Annotation"). P-2019.06 does not check a pin name against it: a
//! `*|I` record whose pin names no terminal of a resistor (`RA:Q`) is
//! expanded with no message (kit `scripts/hspice_kit/dspf_hier`,
//! `hier_pin_unknown`). So the rule only reports how a file fits the
//! netlist (diagnostic `dspf_pin_unknown`).
//!
//! The rule reads the first letter of the pin name, in any letter case:
//! for M and J elements `D`, `G`, `S`, `B` are terminals 1 to 4; for Q
//! elements `C`, `B`, `E`, `S`; for R, C and D elements `A` or `P` is
//! terminal 1, `M`, `B`, `C` or `N` terminal 2, and `S` terminal 3. A pin
//! name that is a number `n` (from 1) is terminal `n` of any element (an
//! assumed variant: the guide does not list it).

use crate::model::ElemKind;

/// The default terminal names of an element type, by terminal (from 0):
/// the first letters that name each one. `None`: the type has no rule.
fn letters(kind: ElemKind) -> Option<&'static [&'static [u8]]> {
    const MOS: &[&[u8]] = &[b"d", b"g", b"s", b"b"];
    const BJT: &[&[u8]] = &[b"c", b"b", b"e", b"s"];
    const TWO: &[&[u8]] = &[b"ap", b"mbcn", b"s"];
    match kind {
        ElemKind::Mosfet | ElemKind::Other(b'j') => Some(MOS),
        ElemKind::Bjt => Some(BJT),
        ElemKind::Resistor | ElemKind::Capacitor | ElemKind::Diode => Some(TWO),
        _ => None,
    }
}

/// The terminal (from 0) of an element of type `kind` with `pins` nodes
/// that the pin name `pin` names, when it names one it has.
pub(super) fn terminal(kind: ElemKind, pins: usize, pin: &str) -> Option<usize> {
    let by_number = pin.parse::<usize>().ok().filter(|&n| n >= 1).map(|n| n - 1);
    let by_letter = || {
        let first = pin.bytes().next()?.to_ascii_lowercase();
        letters(kind)?.iter().position(|l| l.contains(&first))
    };
    by_number.or_else(by_letter).filter(|&t| t < pins)
}

/// The default terminal names of `kind`, for a message (`D, G, S, B`).
pub(super) fn names(kind: ElemKind) -> String {
    match letters(kind) {
        Some(l) => l
            .iter()
            .map(|t| {
                t.iter()
                    .map(|&c| (c.to_ascii_uppercase() as char).to_string())
                    .collect::<Vec<_>>()
                    .join(" or ")
            })
            .collect::<Vec<_>>()
            .join(", "),
        None => "no default names (only terminal numbers)".to_owned(),
    }
}

#[cfg(test)]
mod tests {
    use super::{names, terminal};
    use crate::model::ElemKind;

    #[test]
    fn default_terminals() {
        assert_eq!(terminal(ElemKind::Mosfet, 4, "G"), Some(1));
        assert_eq!(terminal(ElemKind::Mosfet, 4, "drain"), Some(0));
        assert_eq!(terminal(ElemKind::Mosfet, 4, "b"), Some(3));
        assert_eq!(terminal(ElemKind::Mosfet, 4, "Q"), None);
        assert_eq!(terminal(ElemKind::Bjt, 3, "E"), Some(2));
        assert_eq!(terminal(ElemKind::Bjt, 3, "S"), None);
        assert_eq!(terminal(ElemKind::Resistor, 2, "PLUS"), Some(0));
        assert_eq!(terminal(ElemKind::Resistor, 2, "N"), Some(1));
        assert_eq!(terminal(ElemKind::Diode, 2, "C"), Some(1));
        assert_eq!(terminal(ElemKind::Capacitor, 2, "2"), Some(1));
        assert_eq!(terminal(ElemKind::Capacitor, 2, "3"), None);
        assert_eq!(terminal(ElemKind::Inductor, 2, "A"), None);
        assert_eq!(terminal(ElemKind::Other(b'j'), 3, "g"), Some(1));
        assert_eq!(names(ElemKind::Mosfet), "D, G, S, B");
        assert_eq!(names(ElemKind::Resistor), "A or P, M or B or C or N, S");
    }
}
