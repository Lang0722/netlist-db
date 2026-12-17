//! The answers of a language server about the names of a [`Document`],
//! from the engine: the C header `../include/spice/language.h`
//! (`../src/language/`). Each answer is the JSON that the engine writes;
//! the header gives its shape.
//!
//! A question names a place in each open document whose deck holds it,
//! the document's own deck first. An answer that needs the hierarchy facts
//! of a deck that are not computed yet is `{"waits": k}` when it is asked
//! with `wait`: [`Document::evaluate`] computes them (on a thread of its
//! own), and the question is asked again.

use crate::{
    Netlist,
    editor::{Document, TextPlace},
    engine::{self, arg, take_text},
};
use serde::Deserialize;
use serde_json::Value;
use std::{ptr::NonNull, sync::Arc};

mod ffi {
    use crate::{
        editor::{TextPlace, ffi::Document},
        engine::ffi::{Deck, Str},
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
            wait: bool,
        ) -> *mut c_char;
        pub fn spice_language_references(
            places: *const Place,
            count: usize,
            wait: bool,
        ) -> *mut c_char;
        pub fn spice_language_highlights(place: *const Place, wait: bool) -> *mut c_char;
        pub fn spice_language_call_item(
            places: *const Place,
            count: usize,
            wait: bool,
        ) -> *mut c_char;
        pub fn spice_language_calls(
            place: *const Place,
            stands: Str,
            outgoing: bool,
            by_line: bool,
            wait: bool,
        ) -> *mut c_char;
        pub fn spice_language_net_item(
            places: *const Place,
            count: usize,
            wait: bool,
        ) -> *mut c_char;
        pub fn spice_language_net_steps(place: *const Place, up: bool, wait: bool) -> *mut c_char;
        pub fn spice_language_scopes(place: *const Place, wait: bool) -> *mut c_char;
        pub fn spice_language_pin_names(
            place: *const Place,
            from: TextPlace,
            to: TextPlace,
            wait: bool,
        ) -> *mut c_char;
        pub fn spice_document_evaluate(document: *const Document);
        pub fn spice_document_session(document: *const Document) -> *const Deck;
        pub fn spice_document_rooted(
            document: *const Document,
            top: Str,
            error: *mut *mut c_char,
        ) -> *mut Deck;
    }
}

/// A place of a document's deck: a file of it and a byte of its text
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

/// Where the name at the places is defined
pub fn definition(places: &[Place], wait: bool) -> Value {
    ask_all(places, |places, count| unsafe {
        ffi::spice_language_definition(places, count, wait)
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
    pub declarations: Vec<Text>,
    #[serde(default)]
    pub uses: Vec<Text>,
}

/// The places that name what the name at the places names
pub fn references(places: &[Place], wait: bool) -> References {
    let places: Vec<ffi::Place> = places.iter().map(raw).collect();
    // SAFETY: as for the questions above.
    let json = unsafe { ffi::spice_language_references(places.as_ptr(), places.len(), wait) };
    let text = take_text(json).expect("memory for the answer");
    serde_json::from_str(&text).expect("the engine writes JSON")
}

/// The places of the document of `place` that name what the name there
/// names
pub fn highlights(place: &Place, wait: bool) -> Value {
    answer(unsafe { ffi::spice_language_highlights(&raw(place), wait) })
}

/// The entry of the call tree for the places
pub fn call_item(places: &[Place], wait: bool) -> Value {
    ask_all(places, |places, count| unsafe {
        ffi::spice_language_call_item(places, count, wait)
    })
}

/// The calls of the entry at `place` that stands for `stands`
pub fn calls(place: &Place, stands: &str, outgoing: bool, by_line: bool, wait: bool) -> Value {
    answer(unsafe { ffi::spice_language_calls(&raw(place), arg(stands), outgoing, by_line, wait) })
}

/// The net that the word at the places names
pub fn net_item(places: &[Place], wait: bool) -> Value {
    ask_all(places, |places, count| unsafe {
        ffi::spice_language_net_item(places, count, wait)
    })
}

/// Where the net named at `place` goes on, up or down
pub fn net_steps(place: &Place, up: bool, wait: bool) -> Value {
    answer(unsafe { ffi::spice_language_net_steps(&raw(place), up, wait) })
}

/// The instance paths in which `place` is read
pub fn scopes(place: &Place, wait: bool) -> Value {
    answer(unsafe { ffi::spice_language_scopes(&raw(place), wait) })
}

/// The port names of the nodes of the `X` lines of the document of
/// `place`, from `from` to `to`
pub fn pin_names(place: &Place, from: TextPlace, to: TextPlace, wait: bool) -> Value {
    answer(unsafe { ffi::spice_language_pin_names(&raw(place), from, to, wait) })
}

impl Document {
    /// Computes the hierarchy facts of the deck.
    pub fn evaluate(&self) {
        // SAFETY: the document is live.
        unsafe { ffi::spice_document_evaluate(self.raw()) }
    }

    /// The query session on the deck of `document`; `None` when the
    /// document cannot be read.
    pub fn session(document: &Arc<Document>) -> Option<Netlist> {
        // SAFETY: the document is live, and owns its session.
        let deck = unsafe { ffi::spice_document_session(document.raw()) };
        let deck = NonNull::new(deck.cast_mut())?;
        // SAFETY: the session lives as long as the document, which the
        // netlist keeps.
        let deck = unsafe { engine::Deck::borrowed(deck, document.clone()) };
        Some(Netlist::of_engine(deck))
    }

    /// A query session on the parse of this document with the subckt
    /// `top` as its root, with its hierarchy facts computed. `Err`: why
    /// there is none.
    pub fn rooted(&self, top: &str) -> Result<Netlist, String> {
        let mut error = std::ptr::null_mut();
        // SAFETY: the document is live, and `top` lives during the call.
        let deck = unsafe { ffi::spice_document_rooted(self.raw(), arg(top), &mut error) };
        match NonNull::new(deck) {
            // SAFETY: the session is new, and nothing else frees it.
            Some(deck) => Ok(Netlist::of_engine(unsafe { engine::Deck::owned(deck) })),
            None => Err(take_text(error).unwrap_or_else(|| "no memory for the session".to_owned())),
        }
    }
}
