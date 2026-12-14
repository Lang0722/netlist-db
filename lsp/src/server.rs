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
    calls::{Cell, incoming, item, item_at, outgoing},
    deck::{Buffers, Deck, Place, Uris},
    diagnostics::Diagnostic,
    evals::{EvalCache, Loaded},
    evaluate::{
        Blocked, EvalKey, Evaluated, Evaluations, Scoped, element_values, param_values, scope_at,
    },
    fold::{folds, within},
    hover::{element_text, hover, param_text},
    index::DefKind,
    inlay::{hints, pin_names},
    lines::Position,
    nets::{Hops, down, net_at, net_of, places, places_below, up, where_text},
    parse::{Parse, parse},
    proto,
    resolve::{
        Asked, Found, Named, asked, find_all, find_named, named, net_references, references,
    },
    rpc::{error_response, notification, read_message, response, write_message},
    symbols::Symbol,
    uri,
};
use serde_json::{Value, json};
use std::{
    collections::{HashMap, HashSet},
    io::{self, BufRead, Write},
    panic::{AssertUnwindSafe, catch_unwind},
    path::{Path, PathBuf},
    sync::{
        Arc,
        mpsc::{Receiver, RecvTimeoutError, Sender, channel},
    },
    thread,
    time::{Duration, Instant, SystemTime},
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

/// The most characters of the line of a definition that
/// `hspiceNetlist/definitionOfName` gives (a `.subckt` line can name
/// thousands of ports)
const MAX_LINE_SHOWN: usize = 120;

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
    /// The outline of each open document, of its last parse
    outlines: HashMap<PathBuf, Vec<Symbol>>,
    /// The parses that run, by the document of their deck
    parsing: HashMap<PathBuf, Parsing>,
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
    /// Whether it wants the port names of the nodes of `X` lines there
    pin_names: bool,
    /// The most folds that the editor shows; `None`: it did not say
    fold_limit: Option<usize>,
    /// The documents whose text the server read from the disk, because
    /// the editor shows them and does not give them (`hspiceNetlist/openFile`),
    /// each with the time of the file when it was read
    from_disk: HashMap<PathBuf, Option<SystemTime>>,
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
            buffers: HashMap::new(),
            uris: HashMap::new(),
            decks: HashMap::new(),
            outlines: HashMap::new(),
            parsing: HashMap::new(),
            included: HashMap::new(),
            clock: 0,
            changed_at: HashMap::new(),
            evals: EvalCache::default(),
            pending: Vec::new(),
            events,
            inbox,
            inlay_hints: true,
            pin_names: true,
            fold_limit: None,
            from_disk: HashMap::new(),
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
                    retry = Retry::WaitingFor(Wait::Evaluation(loaded.key.clone()));
                    self.evals.finish(loaded);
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

    /// The reply to the request `id`; `Err`: what it waits for (the load
    /// of an evaluation is started).
    fn answer(
        &mut self,
        id: &Value,
        method: &str,
        params: &Value,
        patience: Patience,
    ) -> Result<Value, Wait> {
        // (a fault in one answer must not end the session)
        let outcome = catch_unwind(AssertUnwindSafe(|| self.request(method, params, patience)));
        Ok(match outcome {
            Ok(Outcome::Done(result)) => response(id, result),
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
        let result = match method {
            "initialize" => {
                let options = &params["initializationOptions"];
                self.inlay_hints = options["inlayHints"].as_bool().unwrap_or(true);
                self.pin_names = options["pinNames"].as_bool().unwrap_or(true);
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
            "textDocument/references" => self.references(params, patience),
            "textDocument/documentHighlight" => self.highlights(params, patience),
            "textDocument/hover" => self.hover(params, patience),
            "textDocument/inlayHint" => self.inlay_hints(params, patience),
            "textDocument/prepareCallHierarchy" => self.call_item(params, patience),
            "callHierarchy/incomingCalls" => self.calls(params, Direction::Incoming, patience),
            "callHierarchy/outgoingCalls" => self.calls(params, Direction::Outgoing, patience),
            "textDocument/prepareTypeHierarchy" => self.net_item(params, patience),
            "typeHierarchy/supertypes" => self.net_steps(params, Way::Up, patience),
            "typeHierarchy/subtypes" => self.net_steps(params, Way::Down, patience),
            "hspiceNetlist/definitionOfName" => self.definition_of_name(params, patience),
            _ => return Outcome::NoMethod,
        };
        match result {
            Ok(value) => Outcome::Done(value),
            Err(wait) => Outcome::Wait(wait),
        }
    }

    fn notify(&mut self, method: &str, params: &Value, out: &mut Vec<Value>) {
        let Some(path) = document_path(params) else {
            return;
        };
        let uri = params["textDocument"]["uri"].as_str().unwrap_or_default();
        match method {
            "textDocument/didOpen" => {
                let text = params["textDocument"]["text"].as_str().unwrap_or_default();
                self.from_disk.remove(&path);
                self.uris.insert(path.clone(), uri.to_owned());
                self.set_text(&path, Some(text));
                self.parse_readers(&path);
            }
            // The editor shows a file that it does not give (VS Code
            // gives no extension a file of more than 50 MB): the file on
            // the disk is the document. Sent again, it reads a file that
            // changed.
            "hspiceNetlist/openFile" => {
                let given = self.buffers.contains_key(&path) && !self.from_disk.contains_key(&path);
                let time = std::fs::metadata(&path).and_then(|m| m.modified()).ok();
                if given || self.from_disk.get(&path) == Some(&time) {
                    return;
                }
                let Ok(bytes) = std::fs::read(&path) else {
                    return;
                };
                self.from_disk.insert(path.clone(), time);
                self.uris.insert(path.clone(), uri.to_owned());
                self.set_text(&path, Some(&String::from_utf8_lossy(&bytes)));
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
            "textDocument/didClose" | "hspiceNetlist/closeFile" => {
                // (`closeFile` closes only what `openFile` opened)
                let from_disk = self.from_disk.remove(&path).is_some();
                if method == "hspiceNetlist/closeFile" && !from_disk {
                    return;
                }
                self.set_text(&path, None);
                self.uris.remove(&path);
                self.decks.remove(&path);
                self.outlines.remove(&path);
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
                let runtime = tokio::runtime::Builder::new_current_thread().build().ok()?;
                Some(Box::new(parse(&runtime, &root, &buffers, &uris, revision)))
            }))
            .ok()
            .flatten();
            let _ = events.send(Event::Parsed { root, parse });
        });
    }

    /// Takes the deck of the document `root` that a thread parsed:
    /// publishes its diagnostics, and starts the parse again when a text
    /// that it reads changed meanwhile.
    fn parsed(&mut self, root: &Path, parse: Option<Box<Parse>>, out: &mut Vec<Value>) {
        let again = self.parsing.remove(root).is_some_and(|p| p.again);
        // (the document was closed while its deck was parsed)
        if !self.buffers.contains_key(root) {
            return;
        }
        if let Some(parse) = parse {
            let Parse {
                deck,
                outline,
                faults,
            } = *parse;
            let of_root = |fault: &&Diagnostic| deck.files[fault.file].path == root;
            let found = faults.iter().filter(of_root);
            let found = found.map(|d| proto::diagnostic(&deck, d)).collect();
            if let Some(uri) = self.uris.get(root) {
                out.push(publish(uri, found));
            }
            let included = self.included_diagnostics(&deck, &faults);
            self.publish_included(root, included, out);
            self.decks.insert(root.to_path_buf(), deck);
            self.outlines.insert(root.to_path_buf(), outline);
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
    fn included_diagnostics(
        &self,
        deck: &Deck,
        faults: &[Diagnostic],
    ) -> HashMap<String, Vec<Value>> {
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

    /// The outline of the document of `params`; `null` for a document
    /// that is not open.
    fn document_symbols(&self, params: &Value, patience: Patience) -> Result<Value, Wait> {
        let Some(path) = document_path(params) else {
            return Ok(Value::Null);
        };
        Ok(
            match (self.deck(&path, patience)?, self.outlines.get(&path)) {
                (Some(deck), Some(outline)) => {
                    outline.iter().map(|s| proto::symbol(deck, s)).collect()
                }
                _ => Value::Null,
            },
        )
    }

    fn folding(&self, params: &Value) -> Value {
        let Some(text) = document_path(params).and_then(|path| self.buffers.get(&path)) else {
            return Value::Null;
        };
        let found = folds(text);
        let found = match self.fold_limit {
            Some(limit) => within(found, limit),
            None => found,
        };
        found.iter().map(proto::fold).collect()
    }

    /// The document and the position of `params`, in the deck of the
    /// document; `None` for a document that is not open and for a
    /// position outside its text.
    fn cursor(&self, params: &Value, patience: Patience) -> Result<Option<Cursor<'_>>, Wait> {
        let Some(path) = document_path(params) else {
            return Ok(None);
        };
        let Some(deck) = self.deck(&path, patience)? else {
            return Ok(None);
        };
        self.readers_parsed(&path, patience)?;
        let cursor = position_of(&params["position"]).and_then(|position| {
            let place = deck.locate(&path, position)?;
            Some(Cursor {
                path,
                position,
                deck,
                place,
            })
        });
        Ok(cursor)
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

    fn definition(&self, params: &Value, patience: Patience) -> Result<Value, Wait> {
        Ok(self
            .cursor(params, patience)?
            .and_then(|c| Some((c.deck, asked(c.deck, c.place)?)))
            .and_then(|(deck, asked)| self.find_in_decks(deck, &asked))
            .map_or(Value::Null, |(deck, found)| match &found[..] {
                [one] => proto::location(deck, one),
                several => several.iter().map(|f| proto::location(deck, f)).collect(),
            }))
    }

    /// Where the deck of the document of `params` defines the name
    /// `name`, for an editor that has no position to give (see
    /// `hspiceNetlist/openFile`): `locations`, each with the text of its
    /// line, and `more` when there are others. `reading`: the deck is
    /// still parsed, and the same request can be sent again.
    fn definition_of_name(&self, params: &Value, patience: Patience) -> Result<Value, Wait> {
        let path = document_path(params);
        let name = params["name"].as_str().unwrap_or_default();
        let deck = match &path {
            Some(path) => self.deck(path, patience)?,
            None => None,
        };
        let Some(deck) = deck else {
            let reading = path
                .and_then(|path| self.parsing.get(&path))
                .is_some_and(|parsing| parsing.running);
            return Ok(json!({"reading": reading, "locations": [], "more": false}));
        };
        let (found, more) = find_named(deck, name);
        let locations: Vec<Value> = found
            .iter()
            .map(|f| {
                let text = &deck.files[f.file].text;
                let (start, end) = deck.lines(f.file).line_span(text, f.span.start);
                let line: String = text[start..end]
                    .trim()
                    .chars()
                    .take(MAX_LINE_SHOWN)
                    .collect();
                let mut location = proto::location(deck, f);
                location["text"] = json!(line);
                location
            })
            .collect();
        Ok(json!({"reading": false, "locations": locations, "more": more}))
    }

    /// The places that name the definition at the position of `params`,
    /// in every deck that holds the document: a subckt of a file that is
    /// open for itself is called from the decks that include the file.
    fn references(&self, params: &Value, patience: Patience) -> Result<Value, Wait> {
        let Some(cursor) = self.cursor(params, patience)? else {
            return Ok(Value::Null);
        };
        let with_declaration = params["context"]["includeDeclaration"].as_bool() == Some(true);
        let mut declarations = Vec::new();
        let mut uses = Vec::new();
        // the places of a net that is not a port
        let mut nets = Vec::new();
        for (deck, place) in self.candidates(&cursor.path, cursor.position) {
            let def = match named(deck, place) {
                Some(Named::Def(def)) => def,
                Some(Named::Net { name, level }) => {
                    // with what is below it
                    let places = places_below(deck, &net_of(deck, &name, level));
                    nets.extend(places.iter().map(|found| proto::location(deck, found)));
                    continue;
                }
                None => continue,
            };
            let d = &deck.index.defs[def];
            let declaration = Found {
                file: d.file,
                span: d.name,
                def: Some(def),
            };
            declarations.push(proto::location(deck, &declaration));
            let mut found = references(deck, def, None);
            if d.kind == DefKind::Port {
                // the net of the port in its subckt is among them; what
                // is below it comes after
                let port = net_of(deck, deck.text(d.file, &d.name), d.level);
                let known: Vec<(usize, usize)> =
                    found.iter().map(|f| (f.file, f.span.start)).collect();
                let below = places_below(deck, &port).into_iter();
                found.extend(below.filter(|f| !known.contains(&(f.file, f.span.start))));
            }
            uses.extend(found.iter().map(|found| proto::location(deck, found)));
        }
        if declarations.is_empty() && nets.is_empty() {
            return Ok(Value::Null);
        }
        uses.extend(nets);
        if !with_declaration {
            declarations.clear();
        }
        // (two decks that hold one file give its places twice; each one
        // is looked up by its text: a subckt can have 100000 uses)
        let mut seen: HashSet<String> = HashSet::new();
        let all = declarations
            .into_iter()
            .chain(uses)
            .filter(|location| seen.insert(location.to_string()))
            .collect();
        Ok(Value::Array(all))
    }

    /// The places of the document of `params` that name what its
    /// position is on, for the editor to mark: the definition, when it
    /// is in the document, and the uses; for a net, its places in its
    /// own cell.
    fn highlights(&self, params: &Value, patience: Patience) -> Result<Value, Wait> {
        let Some(cursor) = self.cursor(params, patience)? else {
            return Ok(Value::Null);
        };
        let deck = cursor.deck;
        let within = Some(cursor.path.as_path());
        let mut marks: Vec<Value> = Vec::new();
        let mut mark = |found: &Found, defined: bool| {
            marks.push(proto::highlight(deck, found, defined));
        };
        match named(deck, cursor.place) {
            Some(Named::Net { name, level }) => {
                for found in places(deck, &net_of(deck, &name, level), within) {
                    mark(&found, false);
                }
            }
            Some(Named::Def(def)) => {
                let d = &deck.index.defs[def];
                if deck.files[d.file].path == cursor.path {
                    let declaration = Found {
                        file: d.file,
                        span: d.name,
                        def: Some(def),
                    };
                    mark(&declaration, true);
                }
                let uses = match d.kind {
                    // (the pins of the `X` lines that connect a port have
                    // other names)
                    DefKind::Port => {
                        let name = deck.text(d.file, &d.name);
                        net_references(deck, name, d.level, within)
                    }
                    _ => references(deck, def, within),
                };
                for found in uses {
                    mark(&found, false);
                }
            }
            None => {}
        }
        Ok(if marks.is_empty() {
            Value::Null
        } else {
            Value::Array(marks)
        })
    }

    /// The hover at the position of `params`: the statement that defines
    /// the name there, and for a parameter or an element its values.
    fn hover(&self, params: &Value, patience: Patience) -> Result<Value, Wait> {
        let Some(cursor) = self.cursor(params, patience)? else {
            return Ok(Value::Null);
        };
        let Some(asked) = asked(cursor.deck, cursor.place) else {
            return Ok(Value::Null);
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
                Err(Blocked::Wait(key)) => return Err(Wait::Evaluation(key)),
                Err(Blocked::Failed(why)) => parts.push(format!("_No values: {why}._")),
                Err(Blocked::NoInstance) => {}
            }
        }
        if parts.is_empty() {
            return Ok(Value::Null);
        }
        Ok(proto::hover(&parts.join("\n\n---\n\n")))
    }

    /// The entry of the call tree for the place of `params`: of the deck
    /// that reads the document from another one, when there is one (it
    /// has the `X` lines that call what the document defines), else of
    /// the deck of the document.
    fn call_item(&self, params: &Value, patience: Patience) -> Result<Value, Wait> {
        let Some(cursor) = self.cursor(params, patience)? else {
            return Ok(Value::Null);
        };
        let found = self
            .candidates(&cursor.path, cursor.position)
            .into_iter()
            .find_map(|(deck, place)| Some((deck, item_at(deck, place)?)));
        Ok(match found {
            Some((deck, item)) => json!([proto::call_item(deck, &item)]),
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
        let Some(deck) = self.deck(&root, patience)? else {
            return Ok(Value::Null);
        };
        let Some(place) = deck.locate(&file, position) else {
            return Ok(Value::Null);
        };
        let cell = match entry["data"]["cell"].as_str() {
            Some("top") => Cell::TopLevel { file: place.file },
            Some("subckt") => {
                let def = deck.index.def_at(place.file, place.offset);
                match def.filter(|def| deck.index.defs[*def].kind == DefKind::Subckt) {
                    Some(def) => Cell::Subckt { def },
                    None => return Ok(Value::Null),
                }
            }
            // (a name with no definition, the count of the entries left out)
            _ => return Ok(json!([])),
        };
        let holder = item(deck, cell).file;
        Ok(match direction {
            // the `X` lines are in the cell that calls
            Direction::Incoming => incoming(deck, cell)
                .iter()
                .map(|call| proto::call(deck, call, "from", call.item.file))
                .collect(),
            Direction::Outgoing => outgoing(deck, cell)
                .iter()
                .map(|call| proto::call(deck, call, "to", holder))
                .collect(),
        })
    }

    /// The net at the place of `params`, as the root of a tree of nets:
    /// of the first deck that holds the document and names a net there.
    fn net_item(&self, params: &Value, patience: Patience) -> Result<Value, Wait> {
        let Some(cursor) = self.cursor(params, patience)? else {
            return Ok(Value::Null);
        };
        let found = self
            .candidates(&cursor.path, cursor.position)
            .into_iter()
            .find_map(|(deck, place)| Some((deck, net_at(deck, place)?)));
        Ok(match found {
            Some((deck, (net, name, word))) => {
                let detail = where_text(deck, &net);
                json!([proto::net_item(deck, &name, &detail, &word, true)])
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
        let Some(deck) = self.deck(&root, patience)? else {
            return Ok(Value::Null);
        };
        let Some((net, _, word)) = deck
            .locate(&file, position)
            .and_then(|place| net_at(deck, place))
        else {
            return Ok(Value::Null);
        };
        let Hops { hops, more } = match way {
            Way::Up => up(deck, &net),
            Way::Down => down(deck, &net),
        };
        let mut steps: Vec<Value> = hops
            .iter()
            .map(|hop| {
                let detail = match way {
                    Way::Up => format!("{} in {}", hop.instance, hop.cell),
                    Way::Down => format!("{}: port of {}", hop.instance, hop.cell),
                };
                let at = Found {
                    file: hop.file,
                    span: hop.span,
                    def: None,
                };
                proto::net_item(deck, &hop.name, &detail, &at, true)
            })
            .collect();
        if more > 0 {
            let name = format!("… {more} more");
            steps.push(proto::net_item(deck, &name, "", &word, false));
        }
        Ok(Value::Array(steps))
    }

    /// The values to show in the lines of the range of `params`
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
        let mut found = Vec::new();
        if self.pin_names {
            found = pin_names(deck, &path, from, to);
        }
        if self.inlay_hints {
            let view = View {
                server: self,
                patience,
            };
            let mut scope = |place: Place| {
                let candidates = self.candidates(&path, deck.position(place));
                scope_at(&candidates, &view, false)
            };
            match hints(deck, &path, from, to, &mut scope) {
                Ok(values) => found.extend(values),
                Err(key) => return Err(Wait::Evaluation(key)),
            }
        }
        Ok(found
            .iter()
            .map(|hint| proto::inlay_hint(deck, hint))
            .collect())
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
            "documentHighlightProvider": true,
            "hoverProvider": true,
            "callHierarchyProvider": true,
            // (the nets through the cells: there is no request for a
            // tree of another kind)
            "typeHierarchyProvider": true,
            "inlayHintProvider": inlay_hints,
            // (the requests `hspiceNetlist/...` for the files that the
            // editor does not give)
            "experimental": {"hspiceNetlistLongFiles": true},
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
