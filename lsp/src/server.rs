//! A session of the server: the documents that the editor has open, the
//! deck of each one, and the answer to each message.
//!
//! The session is one loop over events: a message of the editor, a deck
//! that a thread parsed, or an evaluation that a thread loaded. The loop
//! never parses and never waits: a change of a text starts the parse of
//! the decks that read it, and a request that needs a deck or an
//! evaluation that is not there yet is kept and answered when it arrives,
//! so an answer is never one of an older text. The other messages are
//! answered meanwhile.
use crate::{
    deck::{Buffers, Deck, Parse, Place, Uris, parse},
    evals::{EvalKey, Evaluations, Loaded},
    lines::Position,
    proto,
    rpc::{error_response, notification, read_message, response, write_body},
    uri,
};
use netlist_query::{
    editor::{self, Fault, TextPlace},
    language,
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

/// How long a request waits for a deck or an evaluation; then it is
/// answered with what is there (the deck of an older text, no values).
const PATIENCE: Duration = Duration::from_secs(5);

/// The most diagnostics that are published for a file that is not open
/// (a library can have one warning for each of its lines)
const MAX_INCLUDED_DIAGNOSTICS: usize = 100;

/// The most files that are not open that one deck publishes diagnostics
/// for
const MAX_INCLUDED_FILES: usize = 50;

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
    /// The parse of the document `root` that a thread made; `None` when
    /// it failed
    Parsed {
        root: PathBuf,
        parse: Option<Box<Parse>>,
    },
    /// The input ended
    InputEnd,
}

/// Which calls of a cell are asked for
#[derive(Clone, Copy, PartialEq, Eq)]
enum Direction {
    /// The cells that call it
    Incoming,
    /// The cells that it calls
    Outgoing,
}

/// Which way a net is followed
#[derive(Clone, Copy, PartialEq, Eq)]
enum Way {
    /// To the cells with an `X` line of its subckt
    Up,
    /// Into the subckts of the `X` lines of its cell
    Down,
}

/// What a request waits for
#[derive(Clone, PartialEq, Eq)]
enum Wait {
    /// The deck of this document, which is being parsed
    Deck(PathBuf),
    /// This evaluation, which is being loaded
    Evaluation(EvalKey),
}

/// What a request gives
enum Outcome {
    Done(Value),
    /// A result as JSON text: a long list of places
    Written(String),
    Wait(Wait),
    /// The server does not have the method.
    NoMethod,
}

/// The parse of the deck of a document, on a thread
#[derive(Default)]
struct Parsing {
    running: bool,
    /// A text changed since the parse started: parse again after it
    again: bool,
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
    /// Those too that wait for this, which arrived
    WaitingFor(Wait),
}

/// A request that waits for an evaluation
struct Pending {
    id: Value,
    method: String,
    params: Value,
    deadline: Instant,
    waits_for: Wait,
}

/// What the loop does after a message
#[derive(PartialEq, Eq)]
enum Next {
    Continue,
    Exit,
}

pub struct Server {
    /// The texts of the open documents, by canonical path
    buffers: HashMap<PathBuf, Arc<str>>,
    /// The URI of each open document, as the editor names it, by
    /// canonical path: the answers name the files as the editor does
    uris: Uris,
    /// The deck of each open document, by canonical path
    decks: HashMap<PathBuf, Deck>,
    /// The parses that run, by the document of their deck
    parsing: HashMap<PathBuf, Parsing>,
    /// The files that are not open and have diagnostics published, by
    /// URI, each with the document whose deck published them
    included: HashMap<String, PathBuf>,
    /// Counts the changes of the texts
    clock: u64,
    /// The count at the last change of each file
    changed_at: HashMap<PathBuf, u64>,
    evals: Evaluations,
    pending: Vec<Pending>,
    events: Sender<Event>,
    inbox: Receiver<Event>,
    /// Whether the editor wants values shown in the text
    inlay_hints: bool,
    /// Whether it wants the port names of the nodes of `X` lines there
    pin_names: bool,
    /// The most folds that the editor shows; `None`: it did not say
    fold_limit: Option<usize>,
    /// Whether the editor wants the calls of a cell listed one for each
    /// `X` line, else one for each cell
    calls_by_line: bool,
}

/// The document and the position of a request
struct Cursor<'a> {
    /// The deck of the document
    deck: &'a Deck,
    /// The document in each deck that holds it, its own first
    documents: Vec<(&'a Deck, Place)>,
    /// The position, as the engine counts the columns
    at: TextPlace,
}

impl Server {
    pub fn new() -> io::Result<Self> {
        let (events, inbox) = channel();
        Ok(Self {
            buffers: HashMap::new(),
            uris: HashMap::new(),
            decks: HashMap::new(),
            parsing: HashMap::new(),
            included: HashMap::new(),
            clock: 0,
            changed_at: HashMap::new(),
            evals: Evaluations::default(),
            pending: Vec::new(),
            events,
            inbox,
            inlay_hints: true,
            pin_names: true,
            fold_limit: None,
            calls_by_line: false,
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
            let parses_run = self.parsing.values().any(|p| p.running);
            let deadline = self.pending.iter().map(|p| p.deadline).min();
            let event = match deadline {
                // (the parses that run still have diagnostics to publish)
                None if input_ended && !parses_run => break,
                None if input_ended => match self.inbox.recv_timeout(PATIENCE) {
                    Ok(event) => Some(event),
                    Err(_) => break,
                },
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
                    retry = Retry::WaitingFor(Wait::Evaluation(loaded.key));
                    Next::Continue
                }
                Some(Event::Parsed { root, parse }) => {
                    self.parsed(&root, parse, &mut out);
                    retry = Retry::WaitingFor(Wait::Deck(root));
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
                write_body(output, reply)?;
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
    fn handle(&mut self, message: &Value, out: &mut Vec<String>) -> Next {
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

    /// The reply to the request `id`; `Err`: what it waits for (the load
    /// of an evaluation is started).
    fn answer(
        &mut self,
        id: &Value,
        method: &str,
        params: &Value,
        patience: Patience,
    ) -> Result<String, Wait> {
        // (a fault in one answer must not end the session)
        let outcome = catch_unwind(AssertUnwindSafe(|| self.request(method, params, patience)));
        Ok(match outcome {
            Ok(Outcome::Done(result)) => response(id, &result.to_string()),
            Ok(Outcome::Written(result)) => response(id, &result),
            Ok(Outcome::NoMethod) => {
                error_response(id, METHOD_NOT_FOUND, &format!("no method {method}"))
            }
            Ok(Outcome::Wait(wait)) => {
                if let Wait::Evaluation(key) = &wait {
                    self.start_evaluation(key.clone());
                }
                return Err(wait);
            }
            Err(_) => error_response(id, INTERNAL_ERROR, &format!("{method} failed")),
        })
    }

    /// Answers the requests that wait and that `retry` names: each one
    /// whose time is over, and each one whose deck or evaluation arrived.
    fn answer_pending(&mut self, retry: &Retry, out: &mut Vec<String>) {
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

    /// Starts the evaluation `key` of the deck that is there, unless it
    /// was started.
    fn start_evaluation(&mut self, key: EvalKey) {
        let Some(deck) = self.decks.get(&key.root) else {
            return;
        };
        let (revision, document) = (deck.revision, deck.document().clone());
        let events = self.events.clone();
        self.evals.start(key, revision, document, move |loaded| {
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
        let result = match method {
            "initialize" => {
                let options = &params["initializationOptions"];
                self.inlay_hints = options["inlayHints"].as_bool().unwrap_or(true);
                self.pin_names = options["pinNames"].as_bool().unwrap_or(true);
                self.set_call_listing(options);
                // the folds that the editor shows: what its extension
                // says, else what the client says it prefers
                let preferred = &params["capabilities"]["textDocument"]["foldingRange"];
                self.fold_limit = options["foldingRangeLimit"]
                    .as_u64()
                    .or(preferred["rangeLimit"].as_u64())
                    .map(|limit| usize::try_from(limit).unwrap_or(usize::MAX));
                Ok(capabilities(self.inlay_hints || self.pin_names))
            }
            "shutdown" => Ok(Value::Null),
            "textDocument/foldingRange" => Ok(self.folding(params)),
            "textDocument/documentSymbol" => self.document_symbols(params, patience),
            "textDocument/definition" | "textDocument/declaration" => {
                self.definition(params, patience)
            }
            "textDocument/references" => {
                return match self.references(params, patience) {
                    Ok(written) => Outcome::Written(written),
                    Err(wait) => Outcome::Wait(wait),
                };
            }
            "textDocument/documentHighlight" => self.highlights(params, patience),
            "textDocument/hover" => self.hover(params, patience),
            "textDocument/inlayHint" => self.inlay_hints(params, patience),
            "textDocument/prepareCallHierarchy" => self.call_item(params, patience),
            "callHierarchy/incomingCalls" => self.calls(params, Direction::Incoming, patience),
            "callHierarchy/outgoingCalls" => self.calls(params, Direction::Outgoing, patience),
            "textDocument/prepareTypeHierarchy" => self.net_item(params, patience),
            "typeHierarchy/supertypes" => self.net_steps(params, Way::Up, patience),
            "typeHierarchy/subtypes" => self.net_steps(params, Way::Down, patience),
            _ => return Outcome::NoMethod,
        };
        match result {
            Ok(value) => Outcome::Done(value),
            Err(wait) => Outcome::Wait(wait),
        }
    }

    /// Takes how `options` (the options of `initialize`, or the ones
    /// that changed since) wants the calls of a cell listed, when it says.
    fn set_call_listing(&mut self, options: &Value) {
        if let Some(by_line) = options["callHierarchyInstances"].as_bool() {
            self.calls_by_line = by_line;
        }
    }

    fn notify(&mut self, method: &str, params: &Value, out: &mut Vec<String>) {
        if method == "workspace/didChangeConfiguration" {
            self.set_call_listing(&params["settings"]);
            return;
        }
        let Some(path) = document_path(params) else {
            return;
        };
        let uri = params["textDocument"]["uri"].as_str().unwrap_or_default();
        match method {
            "textDocument/didOpen" => {
                let text = params["textDocument"]["text"].as_str().unwrap_or_default();
                self.uris.insert(path.clone(), uri.to_owned());
                self.set_text(&path, Some(text));
                self.parse_readers(&path);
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
                self.parse_readers(&path);
            }
            "textDocument/didSave" => {
                // (the files on the disk may be new too)
                self.touch(&path);
                self.parse_readers(&path);
            }
            "textDocument/didClose" => {
                self.set_text(&path, None);
                self.uris.remove(&path);
                self.decks.remove(&path);
                self.evals.forget(&path);
                out.push(publish(uri, Vec::new()));
                self.publish_included(&path, HashMap::new(), out);
                self.parse_readers(&path);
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

    /// Starts the parse of the decks that read `path`: the deck of the
    /// document itself, and the decks of the other open documents that
    /// include it.
    fn parse_readers(&mut self, path: &Path) {
        let mut roots: Vec<PathBuf> = self
            .decks
            .iter()
            .filter(|(root, deck)| *root != path && deck.files.iter().any(|f| f.path == path))
            .map(|(root, _)| root.clone())
            .collect();
        roots.sort();
        roots.insert(0, path.to_path_buf());
        for root in roots {
            self.start_parse(&root);
        }
    }

    /// Starts the parse of the deck of the open document `root`, on a
    /// thread, for the texts as they are now. While a parse of it runs,
    /// one more is noted for the end of that one: the texts changed
    /// since it started.
    fn start_parse(&mut self, root: &Path) {
        if !self.buffers.contains_key(root) {
            return;
        }
        let parsing = self.parsing.entry(root.to_path_buf()).or_default();
        if parsing.running {
            parsing.again = true;
            return;
        }
        parsing.running = true;
        parsing.again = false;
        let (buffers, uris, revision) = (self.snapshot(), self.uris.clone(), self.clock);
        let (events, root) = (self.events.clone(), root.to_path_buf());
        thread::spawn(move || {
            let parse = catch_unwind(AssertUnwindSafe(|| {
                Box::new(parse(&root, &buffers, &uris, revision))
            }))
            .ok();
            let _ = events.send(Event::Parsed { root, parse });
        });
    }

    /// Takes the deck of the document `root` that a thread parsed:
    /// publishes its diagnostics, and starts the parse again when a text
    /// that it reads changed meanwhile.
    fn parsed(&mut self, root: &Path, parse: Option<Box<Parse>>, out: &mut Vec<String>) {
        let again = self.parsing.remove(root).is_some_and(|p| p.again);
        // (the document was closed while its deck was parsed)
        if !self.buffers.contains_key(root) {
            return;
        }
        if let Some(parse) = parse {
            let Parse { deck, faults } = *parse;
            let of_root = |fault: &&Fault| deck.files[fault.file].path == root;
            let found = faults.iter().filter(of_root);
            let found = found.map(|d| proto::diagnostic(&deck, d)).collect();
            if let Some(uri) = self.uris.get(root) {
                out.push(publish(uri, found));
            }
            let included = self.included_diagnostics(&deck, &faults);
            self.publish_included(root, included, out);
            self.evals.forget(root);
            // (the parse of a long deck takes a while to free)
            if let Some(replaced) = self.decks.insert(root.to_path_buf(), deck) {
                thread::spawn(move || drop(replaced));
            }
        }
        // a text of the deck changed after the parse read it (also a file
        // that only this parse found the deck to include)
        let behind = self
            .decks
            .get(root)
            .is_some_and(|deck| self.is_behind(deck));
        if again || behind {
            self.start_parse(root);
        }
    }

    /// Whether a text that `deck` reads changed after its parse read it
    fn is_behind(&self, deck: &Deck) -> bool {
        deck.revision < self.revision(&deck.root)
    }

    /// The deck of the open document `path`, of the texts as they are
    /// now; `Err` while it is parsed. A request whose time is over takes
    /// the deck that is there, of an older text; `None` when there is
    /// none.
    fn deck(&self, path: &Path, patience: Patience) -> Result<Option<&Deck>, Wait> {
        let deck = self.decks.get(path);
        let current = deck.is_some_and(|deck| !self.is_behind(deck));
        let parses = self.parsing.get(path).is_some_and(|p| p.running);
        if !current && parses && patience == Patience::Waits {
            return Err(Wait::Deck(path.to_path_buf()));
        }
        Ok(deck)
    }

    /// `Err` while a deck is parsed that may read the document `path`: one
    /// that read it before, and one of a document that was not parsed
    /// yet. What is asked about a word of `path` is looked for in those
    /// decks too (a file opened for itself lacks what the deck that
    /// includes it defines). A request whose time is over does not wait.
    fn readers_parsed(&self, path: &Path, patience: Patience) -> Result<(), Wait> {
        if patience == Patience::Over {
            return Ok(());
        }
        let may_read = |root: &PathBuf| match self.decks.get(root) {
            Some(deck) => deck.files.iter().any(|file| file.path == path),
            None => true,
        };
        let parsed = self
            .parsing
            .iter()
            .filter(|(root, parsing)| parsing.running && may_read(root))
            .map(|(root, _)| root)
            .min();
        match parsed {
            Some(root) => Err(Wait::Deck(root.clone())),
            None => Ok(()),
        }
    }

    /// The diagnostics `faults` of the files of `deck` that are not open
    /// in the editor, by URI: what the parser could not read in a file
    /// that the document includes is a fault of the deck too. An open
    /// file has the diagnostics of its own document.
    fn included_diagnostics(&self, deck: &Deck, faults: &[Fault]) -> HashMap<String, Vec<Value>> {
        let mut by_uri: HashMap<String, Vec<Value>> = HashMap::new();
        for fault in faults {
            let file = &deck.files[fault.file];
            if self.uris.contains_key(&file.path) {
                continue;
            }
            if !by_uri.contains_key(&file.uri) && by_uri.len() >= MAX_INCLUDED_FILES {
                continue;
            }
            let found = by_uri.entry(file.uri.clone()).or_default();
            if found.len() < MAX_INCLUDED_DIAGNOSTICS {
                found.push(proto::diagnostic(deck, fault));
            }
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
        out: &mut Vec<String>,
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

    /// The outline of the document of `params`; `null` for a document
    /// that is not open.
    fn document_symbols(&self, params: &Value, patience: Patience) -> Result<Value, Wait> {
        let Some(path) = document_path(params) else {
            return Ok(Value::Null);
        };
        Ok(match self.deck(&path, patience)? {
            Some(deck) => proto::outline(deck),
            None => Value::Null,
        })
    }

    fn folding(&self, params: &Value) -> Value {
        let Some(text) = document_path(params).and_then(|path| self.buffers.get(&path)) else {
            return Value::Null;
        };
        let found = editor::folds(text, self.fold_limit.unwrap_or(usize::MAX));
        found.iter().map(proto::fold).collect()
    }

    /// The document and the position of `params`; `None` for a document
    /// that is not open.
    fn cursor(&self, params: &Value, patience: Patience) -> Result<Option<Cursor<'_>>, Wait> {
        let Some(path) = document_path(params) else {
            return Ok(None);
        };
        let (Some(deck), Some(position)) = (
            self.deck(&path, patience)?,
            position_of(&params["position"]),
        ) else {
            return Ok(None);
        };
        self.readers_parsed(&path, patience)?;
        let documents = self.documents(deck, &path);
        if documents.is_empty() {
            return Ok(None);
        }
        let at = deck.text_place(&path, position);
        Ok(Some(Cursor {
            deck,
            documents,
            at,
        }))
    }

    /// The place of an entry of a tree that an answer gave: the position
    /// `position` of the file `file` in the deck of the open document
    /// `root`, with the document of the file in that deck. `None` when
    /// the deck is closed or does not hold the file.
    fn entry_place(
        &self,
        root: &Path,
        file: &Path,
        position: Position,
        patience: Patience,
    ) -> Result<Option<(&Deck, Place, TextPlace)>, Wait> {
        let Some(deck) = self.deck(root, patience)? else {
            return Ok(None);
        };
        Ok(deck.files_of(file).next().map(|first| {
            let document = Place {
                file: first,
                offset: 0,
            };
            (deck, document, deck.text_place(file, position))
        }))
    }

    /// The document `path` in each deck that holds it (its first file),
    /// the deck of the document `deck` first; none when that deck does not
    /// hold it.
    fn documents(&self, deck: &'_ Deck, path: &Path) -> Vec<(&Deck, Place)> {
        let mut found: Vec<(&Deck, Place)> = self
            .decks
            .values()
            .filter_map(|other| {
                let file = other.files_of(path).next()?;
                Some((other, Place { file, offset: 0 }))
            })
            .collect();
        found.sort_by_key(|(other, _)| (other.root != deck.root, &other.root));
        if found
            .first()
            .is_none_or(|(first, _)| first.root != deck.root)
        {
            found.clear();
        }
        found
    }

    /// The answer of the engine to `question` about the places of
    /// `candidates`; `Err`: the evaluation of a deck that it waits for.
    fn ask(
        candidates: &[(&Deck, Place)],
        patience: Patience,
        question: impl FnOnce(&[language::Place], bool) -> Value,
    ) -> Result<Value, Wait> {
        let places: Vec<language::Place> = candidates
            .iter()
            .map(|(deck, place)| deck.language_place(*place))
            .collect();
        let answer = question(&places, patience == Patience::Waits);
        match answer["waits"].as_u64() {
            Some(k) => Err(Wait::Evaluation(EvalKey {
                root: candidates[k as usize].0.root.clone(),
                top_cell: answer["top"].as_str().map(str::to_owned),
            })),
            None => Ok(answer),
        }
    }

    /// Where the name at the position of `params` is defined: in the deck
    /// of the document, else in a deck that reads the document. Several
    /// places: the cards of the bins of a model.
    fn definition(&self, params: &Value, patience: Patience) -> Result<Value, Wait> {
        let Some(cursor) = self.cursor(params, patience)? else {
            return Ok(Value::Null);
        };
        let at = cursor.at;
        let answer = Self::ask(&cursor.documents, patience, |places, wait| {
            language::definition(places, at, wait)
        })?;
        let found = answer["found"].as_array().map_or(&[][..], Vec::as_slice);
        let location = |text: &Value| {
            let deck = cursor.documents[text["deck"].as_u64().unwrap_or_default() as usize].0;
            proto::location(deck, text)
        };
        Ok(match found {
            [] => Value::Null,
            [one] => location(one),
            several => several.iter().map(location).collect(),
        })
    }

    /// The places that name what the name at the position of `params`
    /// names, in every deck that holds the document: a subckt of a file
    /// that is open for itself is called from the decks that include the
    /// file.
    fn references(&self, params: &Value, patience: Patience) -> Result<String, Wait> {
        let Some(cursor) = self.cursor(params, patience)? else {
            return Ok("null".to_owned());
        };
        let with_declaration = params["context"]["includeDeclaration"].as_bool() == Some(true);
        let places: Vec<language::Place> = cursor
            .documents
            .iter()
            .map(|(deck, place)| deck.language_place(*place))
            .collect();
        let wait = patience == Patience::Waits;
        let answer = language::references(&places, cursor.at, with_declaration, wait);
        if let Some(k) = answer.waits {
            return Err(Wait::Evaluation(EvalKey {
                root: cursor.documents[k].0.root.clone(),
                top_cell: None,
            }));
        }
        if answer.places.is_empty() {
            return Ok("null".to_owned());
        }
        let all = answer.places.iter().map(|text| {
            (
                cursor.documents[text.deck].0,
                text.file,
                text.start,
                text.end,
            )
        });
        Ok(proto::locations(all))
    }

    /// The places of the document of `params` that name what its
    /// position is on, for the editor to mark: the definition, when it
    /// is in the document, and the uses; for a net, its places in its
    /// own cell.
    fn highlights(&self, params: &Value, patience: Patience) -> Result<Value, Wait> {
        let Some(cursor) = self.cursor(params, patience)? else {
            return Ok(Value::Null);
        };
        let at = cursor.at;
        let answer = Self::ask(&cursor.documents[..1], patience, |places, wait| {
            language::highlights(&places[0], at, wait)
        })?;
        let marks = answer["marks"].as_array().map_or(&[][..], Vec::as_slice);
        Ok(if marks.is_empty() {
            Value::Null
        } else {
            marks
                .iter()
                .map(|mark| proto::highlight(cursor.deck, mark))
                .collect()
        })
    }

    /// The hover at the position of `params`: the statement that defines
    /// the name there, and for a parameter or an element its values.
    fn hover(&self, params: &Value, patience: Patience) -> Result<Value, Wait> {
        let Some(cursor) = self.cursor(params, patience)? else {
            return Ok(Value::Null);
        };
        let at = cursor.at;
        let answer = Self::ask(&cursor.documents, patience, |places, wait| {
            language::hover(places, at, wait)
        })?;
        Ok(match answer["hover"].as_str() {
            Some(text) => proto::hover(text),
            None => Value::Null,
        })
    }

    /// The entry of the call tree for the place of `params`: of the deck
    /// that reads the document from another one, when there is one (it
    /// has the `X` lines that call what the document defines), else of
    /// the deck of the document.
    fn call_item(&self, params: &Value, patience: Patience) -> Result<Value, Wait> {
        let Some(cursor) = self.cursor(params, patience)? else {
            return Ok(Value::Null);
        };
        let at = cursor.at;
        let answer = Self::ask(&cursor.documents, patience, |places, wait| {
            language::call_item(places, at, wait)
        })?;
        let item = &answer["item"];
        Ok(match item["deck"].as_u64() {
            Some(k) => json!([proto::call_item(cursor.documents[k as usize].0, item)]),
            None => Value::Null,
        })
    }

    /// The calls of the entry `item` of `params`, which
    /// [`Server::call_item`] or an earlier answer gave: `null` when its
    /// deck is closed or its text no longer has the entry.
    fn calls(
        &self,
        params: &Value,
        direction: Direction,
        patience: Patience,
    ) -> Result<Value, Wait> {
        let entry = &params["item"];
        let path = |uri: &Value| Some(uri::canonical(&uri::to_path(uri.as_str()?)?));
        let (Some(root), Some(file), Some(position)) = (
            path(&entry["data"]["root"]),
            path(&entry["uri"]),
            position_of(&entry["selectionRange"]["start"]),
        ) else {
            return Ok(Value::Null);
        };
        let Some((deck, document, at)) = self.entry_place(&root, &file, position, patience)? else {
            return Ok(Value::Null);
        };
        let stands = entry["data"]["cell"].as_str().unwrap_or("none");
        let outgoing = direction == Direction::Outgoing;
        let answer = Self::ask(&[(deck, document)], patience, |places, wait| {
            language::calls(&places[0], at, stands, outgoing, self.calls_by_line, wait)
        })?;
        let Some(calls) = answer["calls"].as_array() else {
            return Ok(Value::Null);
        };
        let file = answer["file"].as_u64().unwrap_or_default() as usize;
        Ok(calls
            .iter()
            .map(|call| match direction {
                // the `X` lines are in the cell that calls
                Direction::Incoming => {
                    let holder = call["item"]["file"].as_u64().unwrap_or_default() as usize;
                    proto::call(deck, call, "from", holder)
                }
                // the entry is in the file of its cell, or of its `X` line
                Direction::Outgoing => proto::call(deck, call, "to", file),
            })
            .collect())
    }

    /// The net at the place of `params`, as the root of a tree of nets:
    /// of the first deck that holds the document and names a net there.
    fn net_item(&self, params: &Value, patience: Patience) -> Result<Value, Wait> {
        let Some(cursor) = self.cursor(params, patience)? else {
            return Ok(Value::Null);
        };
        let at = cursor.at;
        let answer = Self::ask(&cursor.documents, patience, |places, wait| {
            language::net_item(places, at, wait)
        })?;
        let net = &answer["net"];
        Ok(match net["deck"].as_u64() {
            Some(k) => {
                let name = net["name"].as_str().unwrap_or_default();
                let detail = net["detail"].as_str().unwrap_or_default();
                let deck = cursor.documents[k as usize].0;
                json!([proto::net_item(deck, name, detail, net, true)])
            }
            None => Value::Null,
        })
    }

    /// Where the net of the entry `item` of `params` goes on, up or
    /// down: one entry for each `X` line on the way. `null` when its
    /// deck is closed or its text no longer has the net.
    fn net_steps(&self, params: &Value, way: Way, patience: Patience) -> Result<Value, Wait> {
        let entry = &params["item"];
        let path = |uri: &Value| Some(uri::canonical(&uri::to_path(uri.as_str()?)?));
        let (Some(root), Some(file), Some(position)) = (
            path(&entry["data"]["root"]),
            path(&entry["uri"]),
            position_of(&entry["selectionRange"]["start"]),
        ) else {
            return Ok(Value::Null);
        };
        if entry["data"]["net"] == false {
            return Ok(json!([]));
        }
        let Some((deck, document, at)) = self.entry_place(&root, &file, position, patience)? else {
            return Ok(Value::Null);
        };
        let answer = Self::ask(&[(deck, document)], patience, |places, wait| {
            language::net_steps(&places[0], at, way == Way::Up, wait)
        })?;
        let Some(hops) = answer["steps"].as_array() else {
            return Ok(Value::Null);
        };
        let mut steps: Vec<Value> = hops
            .iter()
            .map(|hop| {
                let name = hop["name"].as_str().unwrap_or_default();
                let detail = hop["detail"].as_str().unwrap_or_default();
                proto::net_item(deck, name, detail, hop, true)
            })
            .collect();
        let more = answer["more"].as_u64().unwrap_or_default();
        if more > 0 {
            let name = format!("… {more} more");
            steps.push(proto::net_item(deck, &name, "", &answer["word"], false));
        }
        Ok(Value::Array(steps))
    }

    /// The port names and the values to show in the lines of the range
    /// of `params`
    fn inlay_hints(&self, params: &Value, patience: Patience) -> Result<Value, Wait> {
        let Some(path) = document_path(params) else {
            return Ok(Value::Null);
        };
        let (Some(deck), Some(from), Some(to)) = (
            self.deck(&path, patience)?,
            position_of(&params["range"]["start"]),
            position_of(&params["range"]["end"]),
        ) else {
            return Ok(Value::Null);
        };
        self.readers_parsed(&path, patience)?;
        let documents = self.documents(deck, &path);
        if documents.is_empty() {
            return Ok(json!([]));
        }
        let (from, to) = (deck.text_place(&path, from), deck.text_place(&path, to));
        let (values, pins) = (self.inlay_hints, self.pin_names);
        let answer = Self::ask(&documents, patience, |places, wait| {
            language::hints(places, from, to, values, pins, wait)
        })?;
        let hints = answer["hints"].as_array().map_or(&[][..], Vec::as_slice);
        Ok(hints
            .iter()
            .map(|hint| proto::inlay_hint(deck, hint))
            .collect())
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
            "documentHighlightProvider": true,
            "hoverProvider": true,
            "callHierarchyProvider": true,
            // (the nets through the cells: there is no request for a
            // tree of another kind)
            "typeHierarchyProvider": true,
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
fn publish(uri: &str, diagnostics: Vec<Value>) -> String {
    notification(
        "textDocument/publishDiagnostics",
        &json!({"uri": uri, "diagnostics": diagnostics}),
    )
}
