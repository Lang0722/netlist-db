//! The answers of a language server about the names of a [`Document`],
//! from the engine: the C header `../include/spice/language.h`
//! (`../src/language/`). Each answer is the JSON that the engine writes;
//! the header gives its shape.
//!
//! A question is about a place as written of a document: it names the
//! document in each open document whose deck holds it, the document's own
//! deck first. An answer that needs the hierarchy facts
//! of a deck that are not computed yet is `{"waits": k}` when it is asked
//! with `wait`: [`Document::evaluate`] computes them (on a thread of its
//! own), and the question is asked again. So does a hover that waits for
//! a session with a subckt as its root ([`Document::evaluate_as_top`]).

use crate::{
    editor::{Document, TextPlace},
    engine::{arg, take_text},
};
use serde::Deserialize;
use serde_json::Value;

mod ffi {
    use crate::{
        editor::{TextPlace, ffi::Document},
        engine::ffi::Str,
    };
    use std::ffi::c_char;

    /// `spice_language_place`
    #[repr(C)]
    pub struct Place {
        pub document: *const Document,
        pub file: usize,
        pub offset: usize,
    }

    unsafe extern "C" {
        pub fn spice_language_definition(
            places: *const Place,
            count: usize,
            at: TextPlace,
            wait: bool,
        ) -> *mut c_char;
        pub fn spice_language_references(
            places: *const Place,
            count: usize,
            at: TextPlace,
            declarations: bool,
            wait: bool,
        ) -> *mut c_char;
        pub fn spice_language_highlights(
            place: *const Place,
            at: TextPlace,
            wait: bool,
        ) -> *mut c_char;
        pub fn spice_language_call_item(
            places: *const Place,
            count: usize,
            at: TextPlace,
            wait: bool,
        ) -> *mut c_char;
        pub fn spice_language_calls(
            place: *const Place,
            at: TextPlace,
            stands: Str,
            outgoing: bool,
            by_line: bool,
            wait: bool,
        ) -> *mut c_char;
        pub fn spice_language_net_item(
            places: *const Place,
            count: usize,
            at: TextPlace,
            wait: bool,
        ) -> *mut c_char;
        pub fn spice_language_net_steps(
            place: *const Place,
            at: TextPlace,
            up: bool,
            wait: bool,
        ) -> *mut c_char;
        pub fn spice_language_hover(
            places: *const Place,
            count: usize,
            at: TextPlace,
            wait: bool,
        ) -> *mut c_char;
        pub fn spice_language_hints(
            places: *const Place,
            count: usize,
            from: TextPlace,
            to: TextPlace,
            values: bool,
            pins: bool,
            wait: bool,
        ) -> *mut c_char;
        pub fn spice_document_evaluate(document: *const Document);
        pub fn spice_document_evaluate_as_top(document: *const Document, top: Str);
    }
}

/// The document of a question in the deck of an open document that holds
/// it: a file of it (the offset is any)
#[derive(Debug, Clone, Copy)]
pub struct Place<'a> {
    pub document: &'a Document,
    pub file: usize,
    pub offset: usize,
}

fn raw(place: &Place) -> ffi::Place {
    ffi::Place {
        document: place.document.raw(),
        file: place.file,
        offset: place.offset,
    }
}

/// The answer `json` of the engine, which is freed
fn answer(json: *mut std::ffi::c_char) -> Value {
    let text = take_text(json).expect("memory for the answer");
    serde_json::from_str(&text).expect("the engine writes JSON")
}

/// Asks a question about `places` with `ask`.
fn ask_all(
    places: &[Place],
    ask: impl FnOnce(*const ffi::Place, usize) -> *mut std::ffi::c_char,
) -> Value {
    let places: Vec<ffi::Place> = places.iter().map(raw).collect();
    answer(ask(places.as_ptr(), places.len()))
}

// SAFETY, for each question below: the places point to live documents
// that the caller borrows for the call, and the engine reads them during
// the call only.

/// Where the name at `at` of the document of the places is defined
pub fn definition(places: &[Place], at: TextPlace, wait: bool) -> Value {
    ask_all(places, |places, count| unsafe {
        ffi::spice_language_definition(places, count, at, wait)
    })
}

/// A text of an answer: the bytes `start..end` of file `file` of the deck
/// of the place `deck` of the question
#[derive(Debug, Clone, Copy, Deserialize)]
pub struct Text {
    pub deck: usize,
    pub file: usize,
    pub start: usize,
    pub end: usize,
}

/// The answer of [`references`]: read into types, as it can hold a
/// million places
#[derive(Debug, Default, Deserialize)]
pub struct References {
    /// The place whose deck waits for its facts
    #[serde(default)]
    pub waits: Option<usize>,
    #[serde(default)]
    pub places: Vec<Text>,
}

/// The places that name what the name at `at` names, the declarations
/// too when `declarations`
pub fn references(places: &[Place], at: TextPlace, declarations: bool, wait: bool) -> References {
    let places: Vec<ffi::Place> = places.iter().map(raw).collect();
    // SAFETY: as for the questions above.
    let json = unsafe {
        ffi::spice_language_references(places.as_ptr(), places.len(), at, declarations, wait)
    };
    let text = take_text(json).expect("memory for the answer");
    serde_json::from_str(&text).expect("the engine writes JSON")
}

/// The places of the document of `place` that name what the name at `at`
/// names
pub fn highlights(place: &Place, at: TextPlace, wait: bool) -> Value {
    answer(unsafe { ffi::spice_language_highlights(&raw(place), at, wait) })
}

/// The entry of the call tree for `at`
pub fn call_item(places: &[Place], at: TextPlace, wait: bool) -> Value {
    ask_all(places, |places, count| unsafe {
        ffi::spice_language_call_item(places, count, at, wait)
    })
}

/// The calls of the entry at `at` that stands for `stands`
pub fn calls(
    place: &Place,
    at: TextPlace,
    stands: &str,
    outgoing: bool,
    by_line: bool,
    wait: bool,
) -> Value {
    answer(unsafe {
        ffi::spice_language_calls(&raw(place), at, arg(stands), outgoing, by_line, wait)
    })
}

/// The net that the word at `at` names
pub fn net_item(places: &[Place], at: TextPlace, wait: bool) -> Value {
    ask_all(places, |places, count| unsafe {
        ffi::spice_language_net_item(places, count, at, wait)
    })
}

/// Where the net named at `at` goes on, up or down
pub fn net_steps(place: &Place, at: TextPlace, up: bool, wait: bool) -> Value {
    answer(unsafe { ffi::spice_language_net_steps(&raw(place), at, up, wait) })
}

/// What an editor shows over the name at `at` of the document of
/// `places[0]` (the places: the document in each deck that holds it):
/// `{"hover"}`, or `{"waits": k, "top": subckt}` for a session with that
/// subckt as its root
pub fn hover(places: &[Place], at: TextPlace, wait: bool) -> Value {
    ask_all(places, |places, count| unsafe {
        ffi::spice_language_hover(places, count, at, wait)
    })
}

/// What an editor shows between the words of the document of `places[0]`,
/// from `from` to `to`: the port names of the nodes of `X` lines (`pins`)
/// and the values of expressions (`values`)
pub fn hints(
    places: &[Place],
    from: TextPlace,
    to: TextPlace,
    values: bool,
    pins: bool,
    wait: bool,
) -> Value {
    ask_all(places, |places, count| unsafe {
        ffi::spice_language_hints(places, count, from, to, values, pins, wait)
    })
}

impl Document {
    /// Computes the hierarchy facts of the deck.
    pub fn evaluate(&self) {
        // SAFETY: the document is live.
        unsafe { ffi::spice_document_evaluate(self.raw()) }
    }

    /// Computes the session with the subckt `top` as its root, which
    /// [`hover`] reads.
    pub fn evaluate_as_top(&self, top: &str) {
        // SAFETY: the document is live, and `top` lives during the call.
        unsafe { ffi::spice_document_evaluate_as_top(self.raw(), arg(top)) }
    }
}
