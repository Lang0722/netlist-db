//! A session of the server: the documents that the editor has open, the
//! deck of each one, and the answer to each message.
use crate::{
    deck::{Buffers, Deck, Place},
    diagnostics::diagnostics,
    fold::{FoldKind, folds},
    hover::hover,
    lines::Position,
    resolve::{Asked, Found, asked, find, references},
    rpc::{error_response, notification, read_message, response, write_message},
    symbols::{document_symbols, range},
    uri,
};
use serde_json::{Value, json};
use std::{
    collections::HashMap,
    io::{self, BufRead, Write},
    panic::{AssertUnwindSafe, catch_unwind},
    path::{Path, PathBuf},
    sync::Arc,
    time::Duration,
};

/// A deck whose parse took longer than this is parsed again when its
/// document is saved, not at each change.
const PARSE_AT_EACH_CHANGE: Duration = Duration::from_millis(200);

/// The code of the protocol for a method that the server does not have
const METHOD_NOT_FOUND: i64 = -32601;

/// The code of the protocol for a request that the server failed on
const INTERNAL_ERROR: i64 = -32603;

pub struct Server {
    runtime: tokio::runtime::Runtime,
    /// The texts of the open documents, by canonical path
    buffers: HashMap<PathBuf, String>,
    /// The deck of each open document, by canonical path
    decks: HashMap<PathBuf, Deck>,
    shutdown: bool,
}

/// What the loop does after a message
enum Next {
    Continue,
    Exit,
}

impl Server {
    pub fn new() -> io::Result<Self> {
        Ok(Self {
            runtime: tokio::runtime::Builder::new_current_thread().build()?,
            buffers: HashMap::new(),
            decks: HashMap::new(),
            shutdown: false,
        })
    }

    /// Answers the messages of `input` on `output` until `exit`, or the
    /// end of the input.
    pub fn run(&mut self, input: &mut impl BufRead, output: &mut impl Write) -> io::Result<()> {
        while let Some(message) = read_message(input)? {
            let mut out = Vec::new();
            let next = self.handle(&message, &mut out);
            for reply in &out {
                write_message(output, reply)?;
            }
            if let Next::Exit = next {
                break;
            }
        }
        Ok(())
    }

    /// Handles `message`; the messages to send go to `out`.
    fn handle(&mut self, message: &Value, out: &mut Vec<Value>) -> Next {
        let method = message["method"].as_str().unwrap_or_default();
        let params = &message["params"];
        match message.get("id") {
            // a request
            Some(id) if !method.is_empty() => {
                // (a fault in one answer must not end the session)
                let answer = catch_unwind(AssertUnwindSafe(|| self.request(method, params)));
                out.push(match answer {
                    Ok(Some(result)) => response(id, result),
                    Ok(None) => {
                        error_response(id, METHOD_NOT_FOUND, &format!("no method {method}"))
                    }
                    Err(_) => error_response(id, INTERNAL_ERROR, &format!("{method} failed")),
                });
            }
            // a response to a request of the server: it sends none
            Some(_) => {}
            None => {
                if method == "exit" {
                    return Next::Exit;
                }
                self.notify(method, params, out);
            }
        }
        Next::Continue
    }

    /// The result of the request `method`; `None` for a method that the
    /// server does not have.
    fn request(&mut self, method: &str, params: &Value) -> Option<Value> {
        Some(match method {
            "initialize" => capabilities(),
            "shutdown" => {
                self.shutdown = true;
                Value::Null
            }
            "textDocument/documentSymbol" => self.with_deck(params, |deck, path| {
                Value::Array(document_symbols(deck, path))
            }),
            "textDocument/foldingRange" => self.folding(params),
            "textDocument/definition" | "textDocument/declaration" => self.definition(params),
            "textDocument/references" => self.references(params),
            "textDocument/hover" => self.hover(params),
            _ => return None,
        })
    }

    fn notify(&mut self, method: &str, params: &Value, out: &mut Vec<Value>) {
        let Some(path) = document_path(params) else {
            return;
        };
        match method {
            "textDocument/didOpen" => {
                let text = params["textDocument"]["text"].as_str().unwrap_or_default();
                self.buffers.insert(path.clone(), text.to_owned());
                self.parse(&path, out);
            }
            "textDocument/didChange" => {
                // (full sync: the last change holds the whole text)
                let text = params["contentChanges"]
                    .as_array()
                    .and_then(|changes| changes.last())
                    .and_then(|change| change["text"].as_str());
                if let Some(text) = text {
                    self.buffers.insert(path.clone(), text.to_owned());
                }
                let quick = self
                    .decks
                    .get(&path)
                    .is_none_or(|deck| deck.parse_time <= PARSE_AT_EACH_CHANGE);
                if quick {
                    self.parse(&path, out);
                }
            }
            "textDocument/didSave" => {
                // the decks that read this file are parsed again too
                let readers: Vec<PathBuf> = self
                    .decks
                    .iter()
                    .filter(|(_, deck)| deck.files.iter().any(|f| f.path == path))
                    .map(|(root, _)| root.clone())
                    .collect();
                self.parse(&path, out);
                for root in readers.iter().filter(|root| **root != path) {
                    self.parse(root, out);
                }
            }
            "textDocument/didClose" => {
                self.buffers.remove(&path);
                self.decks.remove(&path);
                out.push(publish(&path, Vec::new()));
            }
            _ => {}
        }
    }

    /// Parses the document `path` and publishes its diagnostics.
    fn parse(&mut self, path: &Path, out: &mut Vec<Value>) {
        if !self.buffers.contains_key(path) {
            return;
        }
        let buffers: Buffers = Arc::new(self.buffers.clone());
        let deck = Deck::load(&self.runtime, path, &buffers);
        out.push(publish(path, diagnostics(&deck, path)));
        self.decks.insert(path.to_path_buf(), deck);
    }

    /// `answer` for the deck of the document of `params`; `null` for a
    /// document that is not open.
    fn with_deck(&self, params: &Value, answer: impl FnOnce(&Deck, &Path) -> Value) -> Value {
        document_path(params)
            .and_then(|path| self.decks.get(&path).map(|deck| answer(deck, &path)))
            .unwrap_or(Value::Null)
    }

    fn folding(&self, params: &Value) -> Value {
        let Some(text) = document_path(params).and_then(|path| self.buffers.get(&path)) else {
            return Value::Null;
        };
        folds(text)
            .iter()
            .map(|fold| {
                let mut range = json!({"startLine": fold.start, "endLine": fold.end});
                if fold.kind == FoldKind::Comment {
                    range["kind"] = json!("comment");
                }
                range
            })
            .collect()
    }

    /// What the text at the position of `params` asks for, in the deck of
    /// its document
    fn asked_at(&self, params: &Value) -> Option<(&Deck, Place, Asked)> {
        let path = document_path(params)?;
        let deck = self.decks.get(&path)?;
        let position = Position {
            line: params["position"]["line"].as_u64()? as u32,
            character: params["position"]["character"].as_u64()? as u32,
        };
        let place = deck.locate(&path, position)?;
        Some((deck, place, asked(deck, place)?))
    }

    /// Where `asked`, of the deck `own`, is defined: in that deck, else in
    /// the deck of another open document (a file opened for itself lacks
    /// what the deck that includes it defines).
    fn find_in_decks<'a>(&'a self, own: &'a Deck, asked: &Asked) -> Option<(&'a Deck, Found)> {
        find(own, asked, true)
            .map(|found| (own, found))
            .or_else(|| {
                self.decks
                    .values()
                    .filter(|deck| !std::ptr::eq(*deck, own))
                    .find_map(|deck| find(deck, asked, false).map(|found| (deck, found)))
            })
    }

    fn definition(&self, params: &Value) -> Value {
        self.asked_at(params)
            .and_then(|(deck, _, asked)| self.find_in_decks(deck, &asked))
            .map_or(Value::Null, |(deck, found)| location(deck, &found))
    }

    fn references(&self, params: &Value) -> Value {
        let Some((deck, place, asked)) = self.asked_at(params) else {
            return Value::Null;
        };
        // the definition under the cursor, or the one that its name finds
        let def = deck
            .index
            .def_at(place.file, place.offset)
            .or_else(|| find(deck, &asked, true).and_then(|found| found.def));
        let Some(def) = def else {
            return Value::Null;
        };
        let mut all: Vec<Value> = references(deck, def)
            .iter()
            .map(|found| location(deck, found))
            .collect();
        if params["context"]["includeDeclaration"].as_bool() == Some(true) {
            let d = &deck.index.defs[def];
            let declaration = Found {
                file: d.file,
                span: d.name,
                def: Some(def),
            };
            all.insert(0, location(deck, &declaration));
        }
        Value::Array(all)
    }

    fn hover(&self, params: &Value) -> Value {
        let Some((own, _, asked)) = self.asked_at(params) else {
            return Value::Null;
        };
        match self.find_in_decks(own, &asked) {
            Some((deck, found)) => json!({
                "contents": {"kind": "markdown", "value": hover(deck, &asked, &found)},
            }),
            None => Value::Null,
        }
    }
}

/// What the server can do, as the result of `initialize`
fn capabilities() -> Value {
    json!({
        "capabilities": {
            // 1: the whole text at each change
            "textDocumentSync": {"openClose": true, "change": 1, "save": true},
            "documentSymbolProvider": true,
            "foldingRangeProvider": true,
            "definitionProvider": true,
            "declarationProvider": true,
            "referencesProvider": true,
            "hoverProvider": true,
        },
        "serverInfo": {"name": "netlist-lsp", "version": env!("CARGO_PKG_VERSION")},
    })
}

/// The canonical path of the document of `params`
fn document_path(params: &Value) -> Option<PathBuf> {
    let uri = params["textDocument"]["uri"].as_str()?;
    uri::to_path(uri).map(|path| uri::canonical(&path))
}

/// The `Location` of `found` of `deck`
fn location(deck: &Deck, found: &Found) -> Value {
    json!({
        "uri": uri::from_path(&deck.files[found.file].path),
        "range": range(deck, found.file, &found.span),
    })
}

/// The notification that publishes the diagnostics of `path`
fn publish(path: &Path, diagnostics: Vec<Value>) -> Value {
    notification(
        "textDocument/publishDiagnostics",
        json!({"uri": uri::from_path(path), "diagnostics": diagnostics}),
    )
}
