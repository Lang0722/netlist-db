//! A session of the server: the documents that the editor has open, the
//! deck of each one, and the answer to each message.
//!
//! The session is one loop over events: a message of the editor, or an
//! evaluation that a thread finished. It never waits for an evaluation: a
//! request that needs one is kept and answered when the evaluation
//! arrives, and the other messages are answered meanwhile.
use crate::{
    deck::{Buffers, Deck, Place, Uris},
    diagnostics::diagnostics,
    evals::{EvalCache, Loaded},
    evaluate::{
        Blocked, EvalKey, Evaluated, Evaluations, Scoped, element_values, param_values, scope_at,
    },
    fold::folds,
    hover::{element_text, hover, param_text},
    index::DefKind,
    inlay::hints,
    lines::Position,
    proto,
    resolve::{Asked, Found, asked, find, find_all, net_references, references},
    rpc::{error_response, notification, read_message, response, write_message},
    symbols::document_symbols,
    uri,
};
use serde_json::{Value, json};
use std::{
    collections::HashMap,
    io::{self, BufRead, Write},
    panic::{AssertUnwindSafe, catch_unwind},
    path::{Path, PathBuf},
    sync::{
        Arc,
        mpsc::{Receiver, RecvTimeoutError, Sender, channel},
    },
    thread,
    time::{Duration, Instant},
};

/// A deck whose parse took longer than this is parsed again when its
/// document is saved, not at each change.
const PARSE_AT_EACH_CHANGE: Duration = Duration::from_millis(200);

/// How long a request waits for an evaluation; then it is answered
/// without the values.
const PATIENCE: Duration = Duration::from_secs(5);

/// The most diagnostics that are published for a file that is not open
/// (a library can have one warning for each of its lines)
const MAX_INCLUDED_DIAGNOSTICS: usize = 100;

/// The most files that are not open that one deck publishes diagnostics
/// for
const MAX_INCLUDED_FILES: usize = 50;

/// What a request says in place of values that are not computed in time
const STILL_COMPUTING: &str = "the values are still being computed";

// The error codes of the protocol
const METHOD_NOT_FOUND: i64 = -32601;
const INTERNAL_ERROR: i64 = -32603;
const REQUEST_CANCELLED: i64 = -32800;

/// What the loop reads
enum Event {
    /// A message of the editor
    Message(Value),
    /// An evaluation that a thread finished
    Loaded(Loaded),
    /// The input ended
    InputEnd,
}

/// What a request gives
enum Outcome {
    Done(Value),
    /// It needs this evaluation, which is not computed yet.
    Wait(EvalKey),
    /// The server does not have the method.
    NoMethod,
}

/// Whether a request still waits for an evaluation
#[derive(Clone, Copy, PartialEq, Eq)]
enum Patience {
    Waits,
    /// Its time is over: it is answered with what is there.
    Over,
}

/// Which of the requests that wait are tried again
#[derive(Clone, PartialEq, Eq)]
enum Retry {
    /// Those whose time is over
    Overdue,
    /// Those too that wait for this evaluation, which arrived
    WaitingFor(EvalKey),
}

/// A request that waits for an evaluation
struct Pending {
    id: Value,
    method: String,
    params: Value,
    deadline: Instant,
    /// The evaluation that it waits for
    waits_for: EvalKey,
}

/// What the loop does after a message
#[derive(PartialEq, Eq)]
enum Next {
    Continue,
    Exit,
}

pub struct Server {
    runtime: tokio::runtime::Runtime,
    /// The texts of the open documents, by canonical path
    buffers: HashMap<PathBuf, Arc<str>>,
    /// The URI of each open document, as the editor names it, by
    /// canonical path: the answers name the files as the editor does
    uris: Uris,
    /// The deck of each open document, by canonical path
    decks: HashMap<PathBuf, Deck>,
    /// The files that are not open and have diagnostics published, by
    /// URI, each with the document whose deck published them
    included: HashMap<String, PathBuf>,
    /// Counts the changes of the texts
    clock: u64,
    /// The count at the last change of each file
    changed_at: HashMap<PathBuf, u64>,
    evals: EvalCache,
    pending: Vec<Pending>,
    events: Sender<Event>,
    inbox: Receiver<Event>,
    /// Whether the editor wants values shown in the text
    inlay_hints: bool,
}

/// The evaluations of a session as a request sees them: one whose time is
/// over sees an evaluation that is not there as failed.
struct View<'a> {
    server: &'a Server,
    patience: Patience,
}

impl Evaluations for View<'_> {
    fn evaluated(&self, key: &EvalKey) -> Evaluated<'_> {
        let revision = self.server.revision(&key.root);
        match self.server.evals.get(key, revision) {
            Evaluated::Pending if self.patience == Patience::Over => {
                Evaluated::Failed(STILL_COMPUTING)
            }
            other => other,
        }
    }
}

/// The document and the position of a request, in the deck of the
/// document
struct Cursor<'a> {
    path: PathBuf,
    position: Position,
    deck: &'a Deck,
    place: Place,
}

impl Server {
    pub fn new() -> io::Result<Self> {
        let (events, inbox) = channel();
        Ok(Self {
            runtime: tokio::runtime::Builder::new_current_thread().build()?,
            buffers: HashMap::new(),
            uris: HashMap::new(),
            decks: HashMap::new(),
            included: HashMap::new(),
            clock: 0,
            changed_at: HashMap::new(),
            evals: EvalCache::default(),
            pending: Vec::new(),
            events,
            inbox,
            inlay_hints: true,
        })
    }

    /// Answers the messages of `input` on `output` until `exit`, or until
    /// the input ends and the requests that wait are answered.
    pub fn run(
        &mut self,
        input: impl BufRead + Send + 'static,
        output: &mut impl Write,
    ) -> io::Result<()> {
        self.read_on_a_thread(input);
        let mut input_ended = false;
        loop {
            let event = match self.pending.iter().map(|p| p.deadline).min() {
                None if input_ended => break,
                None => self.inbox.recv().ok(),
                Some(deadline) => {
                    let wait = deadline.saturating_duration_since(Instant::now());
                    match self.inbox.recv_timeout(wait) {
                        Ok(event) => Some(event),
                        Err(RecvTimeoutError::Timeout) => None,
                        Err(RecvTimeoutError::Disconnected) => break,
                    }
                }
            };
            let mut out = Vec::new();
            // an evaluation that arrived can answer the requests that wait
            let mut retry = Retry::Overdue;
            let next = match event {
                Some(Event::Message(message)) => self.handle(&message, &mut out),
                Some(Event::Loaded(loaded)) => {
                    retry = Retry::WaitingFor(loaded.key.clone());
                    self.evals.finish(loaded);
                    Next::Continue
                }
                Some(Event::InputEnd) => {
                    input_ended = true;
                    Next::Continue
                }
                None => Next::Continue,
            };
            self.answer_pending(&retry, &mut out);
            for reply in &out {
                write_message(output, reply)?;
            }
            if next == Next::Exit {
                break;
            }
        }
        Ok(())
    }

    /// Reads the messages of `input` on a thread of its own, into the
    /// events of the loop.
    fn read_on_a_thread(&self, mut input: impl BufRead + Send + 'static) {
        let events = self.events.clone();
        thread::spawn(move || {
            while let Ok(Some(message)) = read_message(&mut input) {
                if events.send(Event::Message(message)).is_err() {
                    return;
                }
            }
            let _ = events.send(Event::InputEnd);
        });
    }

    /// Handles `message`; the messages to send go to `out`.
    fn handle(&mut self, message: &Value, out: &mut Vec<Value>) -> Next {
        let method = message["method"].as_str().unwrap_or_default();
        let params = &message["params"];
        match message.get("id") {
            // a request
            Some(id) if !method.is_empty() => {
                match self.answer(id, method, params, Patience::Waits) {
                    Ok(reply) => out.push(reply),
                    Err(waits_for) => self.pending.push(Pending {
                        id: id.clone(),
                        method: method.to_owned(),
                        params: params.clone(),
                        deadline: Instant::now() + PATIENCE,
                        waits_for,
                    }),
                }
            }
            // a response to a request of the server: it sends none
            Some(_) => {}
            None if method == "exit" => return Next::Exit,
            None if method == "$/cancelRequest" => {
                let id = &params["id"];
                if let Some(at) = self.pending.iter().position(|p| p.id == *id) {
                    self.pending.remove(at);
                    out.push(error_response(id, REQUEST_CANCELLED, "cancelled"));
                }
            }
            None => self.notify(method, params, out),
        }
        Next::Continue
    }

    /// The reply to the request `id`; `Err`: the evaluation that it waits
    /// for, whose load is started.
    fn answer(
        &mut self,
        id: &Value,
        method: &str,
        params: &Value,
        patience: Patience,
    ) -> Result<Value, EvalKey> {
        // (a fault in one answer must not end the session)
        let outcome = catch_unwind(AssertUnwindSafe(|| self.request(method, params, patience)));
        Ok(match outcome {
            Ok(Outcome::Done(result)) => response(id, result),
            Ok(Outcome::NoMethod) => {
                error_response(id, METHOD_NOT_FOUND, &format!("no method {method}"))
            }
            Ok(Outcome::Wait(key)) => {
                self.start_evaluation(key.clone());
                return Err(key);
            }
            Err(_) => error_response(id, INTERNAL_ERROR, &format!("{method} failed")),
        })
    }

    /// Answers the requests that wait and that `retry` names: each one
    /// whose time is over, and each one whose evaluation arrived.
    fn answer_pending(&mut self, retry: &Retry, out: &mut Vec<Value>) {
        let now = Instant::now();
        let due = |request: &Pending| {
            now >= request.deadline || *retry == Retry::WaitingFor(request.waits_for.clone())
        };
        if !self.pending.iter().any(due) {
            return;
        }
        for mut request in std::mem::take(&mut self.pending) {
            if !due(&request) {
                self.pending.push(request);
                continue;
            }
            let patience = if now >= request.deadline {
                Patience::Over
            } else {
                Patience::Waits
            };
            match self.answer(&request.id, &request.method, &request.params, patience) {
                Ok(reply) => out.push(reply),
                Err(waits_for) => {
                    request.waits_for = waits_for;
                    self.pending.push(request);
                }
            }
        }
    }

    /// Starts the load of the evaluation `key` for the texts as they are
    /// now, unless it is running.
    fn start_evaluation(&mut self, key: EvalKey) {
        let revision = self.revision(&key.root);
        let events = self.events.clone();
        self.evals
            .start(key, revision, self.snapshot(), move |loaded| {
                let _ = events.send(Event::Loaded(loaded));
            });
    }

    /// The texts of the open documents as they are now
    fn snapshot(&self) -> Buffers {
        Arc::new(self.buffers.clone())
    }

    /// The count of the last change of a text that the deck `root` reads
    fn revision(&self, root: &Path) -> u64 {
        let of = |path: &Path| self.changed_at.get(path).copied().unwrap_or(0);
        match self.decks.get(root) {
            Some(deck) => deck.files.iter().map(|f| of(&f.path)).max().unwrap_or(0),
            None => of(root),
        }
    }

    /// The result of the request `method`.
    fn request(&mut self, method: &str, params: &Value, patience: Patience) -> Outcome {
        Outcome::Done(match method {
            "initialize" => {
                let options = &params["initializationOptions"];
                self.inlay_hints = options["inlayHints"].as_bool().unwrap_or(true);
                capabilities(self.inlay_hints)
            }
            "shutdown" => Value::Null,
            "textDocument/documentSymbol" => self.with_deck(params, |deck, path| {
                let outline = document_symbols(deck, path);
                outline.iter().map(|s| proto::symbol(deck, s)).collect()
            }),
            "textDocument/foldingRange" => self.folding(params),
            "textDocument/definition" | "textDocument/declaration" => self.definition(params),
            "textDocument/references" => self.references(params),
            "textDocument/hover" => return self.hover(params, patience),
            "textDocument/inlayHint" => return self.inlay_hints(params, patience),
            _ => return Outcome::NoMethod,
        })
    }

    fn notify(&mut self, method: &str, params: &Value, out: &mut Vec<Value>) {
        let Some(path) = document_path(params) else {
            return;
        };
        let uri = params["textDocument"]["uri"].as_str().unwrap_or_default();
        match method {
            "textDocument/didOpen" => {
                let text = params["textDocument"]["text"].as_str().unwrap_or_default();
                self.uris.insert(path.clone(), uri.to_owned());
                self.set_text(&path, Some(text));
                self.parse_readers(&path, false, out);
            }
            "textDocument/didChange" => {
                // (full sync: the last change holds the whole text)
                let text = params["contentChanges"]
                    .as_array()
                    .and_then(|changes| changes.last())
                    .and_then(|change| change["text"].as_str());
                if let Some(text) = text {
                    self.set_text(&path, Some(text));
                }
                self.parse_readers(&path, false, out);
            }
            "textDocument/didSave" => {
                // (the files on the disk may be new too)
                self.touch(&path);
                self.parse_readers(&path, true, out);
            }
            "textDocument/didClose" => {
                self.set_text(&path, None);
                self.uris.remove(&path);
                self.decks.remove(&path);
                self.evals.forget(&path);
                out.push(publish(uri, Vec::new()));
                self.publish_included(&path, HashMap::new(), out);
                self.parse_readers(&path, false, out);
            }
            _ => {}
        }
    }

    /// Notes that the text of `path` changed.
    fn touch(&mut self, path: &Path) {
        self.clock += 1;
        self.changed_at.insert(path.to_path_buf(), self.clock);
    }

    /// The text of the document `path` in the editor is now `text`
    /// (`None`: the document was closed).
    fn set_text(&mut self, path: &Path, text: Option<&str>) {
        match text {
            Some(text) => self.buffers.insert(path.to_path_buf(), Arc::from(text)),
            None => self.buffers.remove(path),
        };
        self.touch(path);
    }

    /// Parses again the decks that read `path`: the deck of the document
    /// itself, and the decks of the other open documents that include it.
    /// A deck whose parse is slow is parsed only when `slow_too` is set.
    fn parse_readers(&mut self, path: &Path, slow_too: bool, out: &mut Vec<Value>) {
        let mut roots: Vec<PathBuf> = self
            .decks
            .iter()
            .filter(|(root, deck)| *root != path && deck.files.iter().any(|f| f.path == path))
            .map(|(root, _)| root.clone())
            .collect();
        roots.sort();
        roots.insert(0, path.to_path_buf());
        for root in roots {
            let quick = self
                .decks
                .get(&root)
                .is_none_or(|deck| deck.parse_time <= PARSE_AT_EACH_CHANGE);
            if (quick || slow_too) && self.buffers.contains_key(&root) {
                let deck = Deck::load(&self.runtime, &root, &self.snapshot(), &self.uris);
                let found = diagnostics(&deck, &root);
                let found = found.iter().map(|d| proto::diagnostic(&deck, d)).collect();
                if let Some(uri) = self.uris.get(&root) {
                    out.push(publish(uri, found));
                }
                let included = self.included_diagnostics(&deck);
                self.publish_included(&root, included, out);
                self.decks.insert(root, deck);
            }
        }
    }

    /// The diagnostics of the files of `deck` that are not open in the
    /// editor, by URI: what the parser could not read in a file that the
    /// document includes is a fault of the deck too. An open file has the
    /// diagnostics of its own document.
    fn included_diagnostics(&self, deck: &Deck) -> HashMap<String, Vec<Value>> {
        let mut by_uri: HashMap<String, Vec<Value>> = HashMap::new();
        let mut seen = Vec::new();
        for file in &deck.files {
            if self.uris.contains_key(&file.path) || seen.contains(&&file.path) {
                continue;
            }
            seen.push(&file.path);
            let found = diagnostics(deck, &file.path);
            if found.is_empty() || by_uri.len() >= MAX_INCLUDED_FILES {
                continue;
            }
            let found = found
                .iter()
                .take(MAX_INCLUDED_DIAGNOSTICS)
                .map(|d| proto::diagnostic(deck, d))
                .collect();
            by_uri.insert(file.uri.clone(), found);
        }
        by_uri
    }

    /// Publishes `found`, the diagnostics of the files that the deck of
    /// `root` includes, and takes back those that this deck published
    /// before for a file that has none now.
    fn publish_included(
        &mut self,
        root: &Path,
        found: HashMap<String, Vec<Value>>,
        out: &mut Vec<Value>,
    ) {
        let before: Vec<String> = self
            .included
            .iter()
            .filter(|(uri, by)| by.as_path() == root && !found.contains_key(*uri))
            .map(|(uri, _)| uri.clone())
            .collect();
        for uri in before {
            self.included.remove(&uri);
            // (a file that was opened since has the diagnostics of its
            // own document)
            if !self.uris.values().any(|open| *open == uri) {
                out.push(publish(&uri, Vec::new()));
            }
        }
        let mut uris: Vec<&String> = found.keys().collect();
        uris.sort();
        for uri in uris {
            out.push(publish(uri, found[uri].clone()));
            self.included.insert(uri.clone(), root.to_path_buf());
        }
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
        folds(text).iter().map(proto::fold).collect()
    }

    /// The document and the position of `params`, in the deck of the
    /// document
    fn cursor(&self, params: &Value) -> Option<Cursor<'_>> {
        let path = document_path(params)?;
        let deck = self.decks.get(&path)?;
        let position = position_of(&params["position"])?;
        let place = deck.locate(&path, position)?;
        Some(Cursor {
            path,
            position,
            deck,
            place,
        })
    }

    /// Where `asked`, of the deck `own`, is defined: in that deck, else in
    /// the deck of another open document (a file opened for itself lacks
    /// what the deck that includes it defines). Several places: the cards
    /// of the bins of a model.
    fn find_in_decks<'a>(&'a self, own: &'a Deck, asked: &Asked) -> Option<(&'a Deck, Vec<Found>)> {
        let found = find_all(own, asked, true);
        if !found.is_empty() {
            return Some((own, found));
        }
        let mut others: Vec<&Deck> = self
            .decks
            .values()
            .filter(|deck| !std::ptr::eq(*deck, own))
            .collect();
        others.sort_by_key(|deck| &deck.root);
        others.into_iter().find_map(|deck| {
            let found = find_all(deck, asked, false);
            (!found.is_empty()).then_some((deck, found))
        })
    }

    /// The decks that hold the document `path`, each with the place of
    /// `position` in it: the decks of other documents first, then the
    /// deck of the document itself (the order of
    /// [`crate::evaluate::scope_at`]).
    fn candidates(&self, path: &Path, position: Position) -> Vec<(&Deck, Place)> {
        let mut found: Vec<(&Deck, Place)> = self
            .decks
            .values()
            .filter_map(|deck| Some((deck, deck.locate(path, position)?)))
            .collect();
        found.sort_by_key(|(deck, _)| (deck.root == path, &deck.root));
        found
    }

    fn definition(&self, params: &Value) -> Value {
        self.cursor(params)
            .and_then(|c| Some((c.deck, asked(c.deck, c.place)?)))
            .and_then(|(deck, asked)| self.find_in_decks(deck, &asked))
            .map_or(Value::Null, |(deck, found)| match &found[..] {
                [one] => proto::location(deck, one),
                several => several.iter().map(|f| proto::location(deck, f)).collect(),
            })
    }

    /// The places that name the definition at the position of `params`,
    /// in every deck that holds the document: a subckt of a file that is
    /// open for itself is called from the decks that include the file.
    fn references(&self, params: &Value) -> Value {
        let Some(cursor) = self.cursor(params) else {
            return Value::Null;
        };
        let with_declaration = params["context"]["includeDeclaration"].as_bool() == Some(true);
        let mut declarations = Vec::new();
        let mut uses = Vec::new();
        // the places of a net that is not a port
        let mut nets = Vec::new();
        for (deck, place) in self.candidates(&cursor.path, cursor.position) {
            let asked = asked(deck, place);
            // a net: the port of its subckt when it is one, else the
            // places of its level that name it
            let net = match &asked {
                Some(Asked::Node { name, level }) => Some((name, *level)),
                Some(Asked::Pin {
                    node,
                    level: Some(level),
                    ..
                }) => Some((node, *level)),
                _ => None,
            };
            let def = match net {
                Some((name, level)) => {
                    let node = Asked::Node {
                        name: name.clone(),
                        level,
                    };
                    let port = find(deck, &node, true).and_then(|found| found.def);
                    if port.is_none() {
                        nets.extend(
                            net_references(deck, name, level)
                                .iter()
                                .map(|found| proto::location(deck, found)),
                        );
                    }
                    port
                }
                // the definition under the cursor, or the one that its
                // name finds
                None => deck
                    .index
                    .def_at(place.file, place.offset)
                    .or_else(|| find(deck, asked.as_ref()?, true)?.def),
            };
            let Some(def) = def else {
                continue;
            };
            let d = &deck.index.defs[def];
            let declaration = Found {
                file: d.file,
                span: d.name,
                def: Some(def),
            };
            declarations.push(proto::location(deck, &declaration));
            uses.extend(
                references(deck, def)
                    .iter()
                    .map(|found| proto::location(deck, found)),
            );
        }
        if declarations.is_empty() && nets.is_empty() {
            return Value::Null;
        }
        uses.extend(nets);
        if !with_declaration {
            declarations.clear();
        }
        // (two decks that hold one file give its places twice)
        let mut all: Vec<Value> = Vec::new();
        for location in declarations.into_iter().chain(uses) {
            if !all.contains(&location) {
                all.push(location);
            }
        }
        Value::Array(all)
    }

    /// The hover at the position of `params`: the statement that defines
    /// the name there, and for a parameter or an element its values.
    fn hover(&self, params: &Value, patience: Patience) -> Outcome {
        let Some(cursor) = self.cursor(params) else {
            return Outcome::Done(Value::Null);
        };
        let Some(asked) = asked(cursor.deck, cursor.place) else {
            return Outcome::Done(Value::Null);
        };
        let found = self.find_in_decks(cursor.deck, &asked);
        let mut parts: Vec<String> = Vec::new();
        if let Some((deck, places)) = &found {
            let mut text = hover(deck, &asked, &places[0]);
            if places.len() > 1 {
                text.push_str(&format!(
                    "\n\n_The first of {} cards: HSPICE chooses one by the size of the device._",
                    places.len()
                ));
            }
            parts.push(text);
        }
        // what to evaluate: an element (also from the key of one of its
        // parameters), or a name that is a parameter
        let is_param = found
            .and_then(|(deck, places)| Some(deck.index.defs[places[0].def?].kind))
            .is_some_and(|kind| kind == DefKind::Param);
        let evaluated = matches!(asked, Asked::Element { .. } | Asked::CalleeParam { .. })
            || (is_param && matches!(asked, Asked::Name { .. }));
        if evaluated {
            let view = View {
                server: self,
                patience,
            };
            let candidates = self.candidates(&cursor.path, cursor.position);
            match scope_at(&candidates, &view, true) {
                Ok(scoped) => parts.push(values_text(&asked, &scoped, &cursor.path)),
                Err(Blocked::Wait(key)) => return Outcome::Wait(key),
                Err(Blocked::Failed(why)) => parts.push(format!("_No values: {why}._")),
                Err(Blocked::NoInstance) => {}
            }
        }
        if parts.is_empty() {
            return Outcome::Done(Value::Null);
        }
        Outcome::Done(proto::hover(&parts.join("\n\n---\n\n")))
    }

    /// The values to show in the lines of the range of `params`
    fn inlay_hints(&self, params: &Value, patience: Patience) -> Outcome {
        let none = Outcome::Done(Value::Null);
        let Some(path) = document_path(params) else {
            return none;
        };
        let (Some(deck), Some(from), Some(to)) = (
            self.decks.get(&path),
            position_of(&params["range"]["start"]),
            position_of(&params["range"]["end"]),
        ) else {
            return none;
        };
        let view = View {
            server: self,
            patience,
        };
        let mut scope = |place: Place| -> Result<Scoped<'_>, Blocked> {
            let candidates = self.candidates(&path, deck.position(place));
            scope_at(&candidates, &view, false)
        };
        match hints(deck, &path, from, to, &mut scope) {
            Ok(found) => Outcome::Done(
                found
                    .iter()
                    .map(|hint| proto::inlay_hint(deck, hint))
                    .collect(),
            ),
            Err(key) => Outcome::Wait(key),
        }
    }
}

/// The Markdown text of the values of what `asked` names, in the scopes
/// of `scoped`, for a hover in the document `document`
fn values_text(asked: &Asked, scoped: &Scoped, document: &Path) -> String {
    match asked {
        Asked::Element { name, .. } | Asked::CalleeParam { element: name, .. } => {
            element_text(name, scoped, &element_values(scoped, name), document)
        }
        Asked::Name { name, .. } => param_text(name, scoped, &param_values(scoped, name), document),
        Asked::Include(_) | Asked::Pin { .. } | Asked::Node { .. } | Asked::Argument { .. } => {
            String::new()
        }
    }
}

/// What the server can do, as the result of `initialize`
fn capabilities(inlay_hints: bool) -> Value {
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
            "inlayHintProvider": inlay_hints,
        },
        "serverInfo": {"name": "netlist-lsp", "version": env!("CARGO_PKG_VERSION")},
    })
}

/// The canonical path of the document of `params`
fn document_path(params: &Value) -> Option<PathBuf> {
    let uri = params["textDocument"]["uri"].as_str()?;
    uri::to_path(uri).map(|path| uri::canonical(&path))
}

/// The position that `value` writes
fn position_of(value: &Value) -> Option<Position> {
    Some(Position {
        line: value["line"].as_u64()? as u32,
        character: value["character"].as_u64()? as u32,
    })
}

/// The notification that publishes the diagnostics of the document `uri`
fn publish(uri: &str, diagnostics: Vec<Value>) -> Value {
    notification(
        "textDocument/publishDiagnostics",
        json!({"uri": uri, "diagnostics": diagnostics}),
    )
}
