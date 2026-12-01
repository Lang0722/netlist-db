//! The `dc` of a source with no DC value: its function at t=0.

use crate::common::load_text;
use crate::{approx, caveats_hold, golden, param, unresolved};

/// The `dc` of a source with no DC value is its function's value at t=0
/// for the probed forms, with a caveat; other forms are unresolved.
#[test]
fn source_dc_rules() {
    let (_d, net) = load_text(
        "src",
        "* t\n.param v0=0.7\n\
         v1 1 0 PWL(0 'v0' 1n 1)\nv2 2 0 PWL(-1n 0 1n 1)\nv3 3 0 SIN(0.5 1 1meg 0 0 30)\n\
         v4 4 0 AM(1 0.5 1k 1meg 1n)\nv5 5 0 AC 1\nv6 6 0 PULSE('v0*2' 1 0 1n)\n\
         v7 7 0 DC 0.25 SIN(0 1 1meg)\n.end\n",
    );
    let dc = |path: &str| {
        let ep = net.resolve_element(path).unwrap();
        param(&ep, "dc").clone()
    };
    let r = dc("v1");
    assert_eq!(r.value, Some(0.7));
    assert!(caveats_hold(&r, "t=0"), "{:?}", r.caveats);
    approx(dc("v2").value.unwrap(), 0.5);
    approx(dc("v3").value.unwrap(), 1.0);
    // AM before its delay: 0 (golden `src_delay_scale`)
    let r = dc("v4");
    assert_eq!(r.value, Some(0.0));
    assert!(caveats_hold(&r, "t=0"), "{:?}", r.caveats);
    let ep = net.resolve_element("v5").unwrap();
    assert_eq!(param(&ep, "dc").value, Some(0.0));
    assert_eq!(param(&ep, "acphase").value, Some(0.0));
    assert_eq!(dc("v6").value, Some(1.4));
    let r = dc("v7");
    assert_eq!(r.value, Some(0.25));
    assert!(r.caveats.is_empty(), "{:?}", r.caveats);
    // the function itself has no single value
    let ep = net.resolve_element("v7").unwrap();
    assert!(param(&ep, "sin").value.is_none());
}

/// A source function other than PULSE, EXP, SFFM, SIN, PWL and AM has no
/// `dc` value at t=0 (golden/NOTES.md, "Choices not probed"); SFFM with
/// 7 arguments gives its offset (golden `sffm_phase`).
#[test]
fn source_other_functions() {
    let (_d, net) = load_text(
        "pat",
        "* t\nv1 1 0 PAT(1 0 0 1n 1n 5n b1010)\nr1 1 0 1k\n.end\n",
    );
    let ep = net.resolve_element("v1").unwrap();
    assert!(unresolved(param(&ep, "dc")).contains("not resolved"));
    let ep = golden("sffm_phase").resolve_element("v1").unwrap();
    assert_eq!(param(&ep, "dc").value, Some(0.1));
}
