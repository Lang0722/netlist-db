//! Sessions of the server on small decks: the messages of an editor go in,
//! and the answers are read as the protocol writes them.
use netlist_lsp::{
    rpc::{read_message, write_message},
    server::Server,
    uri,
};
use serde_json::{Value, json};
use std::{
    fmt::Write as _,
    fs,
    io::{self, BufReader, Cursor, PipeReader, PipeWriter},
    path::{Path, PathBuf},
    thread,
};

const TOP: &str = "\
* top deck
.include 'cells.inc'
.lib 'models.lib' tt
.param vdd_v=1.8 half='vdd_v/2'
x1 in out vdd 0 inv wn=2u
r1 out 0 'half*1k'
m1 out in 0 0 nch w=1u
.subckt local a b
r1 a b 1k
.ends
x2 in out local
r9 a
.end
";

const CELLS: &str = "\
.subckt inv a y vdd vss wn=1u
mn y a vss vss nch w=wn
mp y a vdd vdd pch w='wn*2'
.ends inv
";

const MODELS: &str = "\
.lib tt
.model nch nmos level=1
.model pch pmos level=1
.endl tt
.lib ff
.model nch nmos level=2
.endl ff
";

/// A folder of the three files, removed when the value is dropped
struct Folder(PathBuf);

impl Folder {
    fn new(name: &str) -> Self {
        let dir = std::env::temp_dir().join(format!("netlist_lsp_{name}_{}", std::process::id()));
        fs::create_dir_all(&dir).unwrap();
        for (file, text) in [
            ("top.sp", TOP),
            ("cells.inc", CELLS),
            ("models.lib", MODELS),
        ] {
            fs::write(dir.join(file), text).unwrap();
        }
        Self(uri::canonical(&dir))
    }

    fn uri(&self, file: &str) -> String {
        uri::from_path(&self.0.join(file))
    }
}

impl Drop for Folder {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

/// The messages of an editor, and their answers once [`Session::run`] ran
#[derive(Default)]
struct Session {
    input: Vec<u8>,
    next_id: u64,
}

impl Session {
    fn send(&mut self, message: Value) {
        write_message(&mut self.input, &message).unwrap();
    }

    fn open(&mut self, uri: &str, text: &str) {
        self.send(json!({"jsonrpc": "2.0", "method": "textDocument/didOpen",
            "params": {"textDocument": {"uri": uri, "text": text}}}));
    }

    /// Sends the request `method` and gives its id.
    fn request(&mut self, method: &str, params: Value) -> u64 {
        self.next_id += 1;
        self.send(
            json!({"jsonrpc": "2.0", "id": self.next_id, "method": method, "params": params}),
        );
        self.next_id
    }

    /// A request about the position `line`, `character` of `uri`
    fn at(&mut self, method: &str, uri: &str, line: u32, character: u32) -> u64 {
        self.request(
            method,
            json!({"textDocument": {"uri": uri},
                "position": {"line": line, "character": character},
                "context": {"includeDeclaration": true}}),
        )
    }

    /// Runs a server on the messages sent so far.
    fn run(self) -> Answers {
        let mut output = Vec::new();
        Server::new()
            .unwrap()
            .run(Cursor::new(self.input), &mut output)
            .unwrap();
        let mut input = Cursor::new(output);
        let mut messages = Vec::new();
        while let Some(message) = read_message(&mut input).unwrap() {
            messages.push(message);
        }
        Answers(messages)
    }
}

/// A server that runs while the test sends: each message is sent when
/// the test has read what the ones before it gave.
struct Live {
    /// `None` once the input is ended
    to_server: Option<PipeWriter>,
    from_server: BufReader<PipeReader>,
    next_id: u64,
    /// The messages of the server so far
    read: Vec<Value>,
}

impl Live {
    fn start() -> Self {
        let (input, to_server) = io::pipe().unwrap();
        let (from_server, mut output) = io::pipe().unwrap();
        thread::spawn(move || {
            let mut server = Server::new().unwrap();
            server.run(BufReader::new(input), &mut output).unwrap();
        });
        Self {
            to_server: Some(to_server),
            from_server: BufReader::new(from_server),
            next_id: 0,
            read: Vec::new(),
        }
    }

    fn notify(&mut self, method: &str, params: Value) {
        let message = json!({"jsonrpc": "2.0", "method": method, "params": params});
        write_message(self.to_server.as_mut().unwrap(), &message).unwrap();
    }

    /// Sends the request `method` and gives its id.
    fn request(&mut self, method: &str, params: Value) -> u64 {
        self.next_id += 1;
        let message =
            json!({"jsonrpc": "2.0", "id": self.next_id, "method": method, "params": params});
        write_message(self.to_server.as_mut().unwrap(), &message).unwrap();
        self.next_id
    }

    /// Waits until the deck of the document `uri` is parsed, of the texts
    /// as they are now: its diagnostics are published by then. (The
    /// outline is asked for, and it waits for the deck.)
    fn parsed(&mut self, uri: &str) {
        self.next_id += 1;
        let id = self.next_id;
        let message = json!({"jsonrpc": "2.0", "id": id,
            "method": "textDocument/documentSymbol", "params": {"textDocument": {"uri": uri}}});
        write_message(self.to_server.as_mut().unwrap(), &message).unwrap();
        loop {
            let message = read_message(&mut self.from_server).unwrap();
            let message = message.expect("the answer, before the server ends");
            let answered = message["id"] == json!(id);
            self.read.push(message);
            if answered {
                return;
            }
        }
    }

    /// Ends the input; gives all the messages of the server.
    fn end(mut self) -> Answers {
        self.to_server = None;
        while let Some(message) = read_message(&mut self.from_server).unwrap() {
            self.read.push(message);
        }
        Answers(self.read)
    }
}

struct Answers(Vec<Value>);

impl Answers {
    fn result(&self, id: u64) -> &Value {
        let answer = self
            .0
            .iter()
            .find(|m| m["id"] == json!(id))
            .expect("an answer to the request");
        &answer["result"]
    }

    /// The last diagnostics published for `uri`
    fn diagnostics(&self, uri: &str) -> &Value {
        let published = self
            .0
            .iter()
            .rev()
            .find(|m| m["method"] == "textDocument/publishDiagnostics" && m["params"]["uri"] == uri)
            .expect("diagnostics for the document");
        &published["params"]["diagnostics"]
    }
}

/// A `Location` as (file name, line, start column, end column)
fn place(location: &Value) -> (String, u64, u64, u64) {
    let path = uri::to_path(location["uri"].as_str().expect("a location")).unwrap();
    let file = Path::new(&path)
        .file_name()
        .unwrap()
        .to_string_lossy()
        .into_owned();
    let range = &location["range"];
    (
        file,
        range["start"]["line"].as_u64().unwrap(),
        range["start"]["character"].as_u64().unwrap(),
        range["end"]["character"].as_u64().unwrap(),
    )
}

fn at(file: &str, line: u64, start: u64, end: u64) -> (String, u64, u64, u64) {
    (file.to_owned(), line, start, end)
}

#[test]
fn a_name_leads_to_its_definition() {
    let folder = Folder::new("definition");
    let top = folder.uri("top.sp");
    let mut s = Session::default();
    s.open(&top, TOP);
    let callee = s.at("textDocument/definition", &top, 4, 17);
    let pin = s.at("textDocument/definition", &top, 4, 3);
    let model = s.at("textDocument/definition", &top, 6, 15);
    let param = s.at("textDocument/definition", &top, 5, 11);
    let nested = s.at("textDocument/definition", &top, 10, 12);
    let include = s.at("textDocument/definition", &top, 1, 3);
    let section = s.at("textDocument/declaration", &top, 2, 8);
    let comment = s.at("textDocument/definition", &top, 0, 3);
    let node = s.at("textDocument/definition", &top, 5, 4);
    let a = s.run();
    assert_eq!(place(a.result(callee)), at("cells.inc", 0, 8, 11));
    // `in` is the first node of `x1`: the port `a` of `inv`
    assert_eq!(place(a.result(pin)), at("cells.inc", 0, 12, 13));
    assert_eq!(place(a.result(model)), at("models.lib", 1, 7, 10));
    assert_eq!(place(a.result(param)), at("top.sp", 3, 17, 21));
    assert_eq!(place(a.result(nested)), at("top.sp", 7, 8, 13));
    assert_eq!(place(a.result(include)), at("cells.inc", 0, 0, 0));
    assert_eq!(place(a.result(section)).0, "models.lib");
    assert_eq!(a.result(comment), &Value::Null);
    // a node of the top level is no definition
    assert_eq!(a.result(node), &Value::Null);
}

#[test]
fn a_document_has_diagnostics_an_outline_and_folds() {
    let folder = Folder::new("outline");
    let top = folder.uri("top.sp");
    let mut s = Session::default();
    let init = s.request("initialize", json!({}));
    s.open(&top, TOP);
    let symbols = s.request(
        "textDocument/documentSymbol",
        json!({"textDocument": {"uri": top}}),
    );
    let folds = s.request(
        "textDocument/foldingRange",
        json!({"textDocument": {"uri": top}}),
    );
    let unknown = s.request("textDocument/unknown", json!({}));
    let a = s.run();
    assert_eq!(a.result(init)["capabilities"]["definitionProvider"], true);
    let diagnostics = a.diagnostics(&top).as_array().unwrap();
    assert_eq!(diagnostics.len(), 1, "{diagnostics:?}");
    assert_eq!(diagnostics[0]["range"]["start"]["line"], 11);
    assert_eq!(diagnostics[0]["severity"], 1);
    let outline = a.result(symbols).as_array().unwrap();
    let names: Vec<&str> = outline
        .iter()
        .map(|s| s["name"].as_str().unwrap())
        .collect();
    assert_eq!(names, ["local", "vdd_v", "half", "x1", "r1", "m1", "x2"]);
    assert_eq!(outline[0]["children"][0]["name"], "r1");
    assert_eq!(outline[0]["range"]["start"]["line"], 7);
    // (the text of a subckt ends where the line after its `.ends` starts)
    assert_eq!(
        outline[0]["range"]["end"],
        json!({"line": 10, "character": 0})
    );
    assert_eq!(outline[3]["detail"], "inv");
    assert_eq!(a.result(folds), &json!([{"startLine": 7, "endLine": 8}]));
    assert!(
        a.0.iter()
            .any(|m| m["id"] == json!(unknown) && m["error"]["code"] == -32601)
    );
}

#[test]
fn the_uses_of_a_definition_are_found() {
    let folder = Folder::new("references");
    let top = folder.uri("top.sp");
    let mut s = Session::default();
    s.open(&top, TOP);
    let subckt = s.at("textDocument/references", &top, 4, 17);
    let param = s.at("textDocument/references", &top, 3, 8);
    let hover = s.at("textDocument/hover", &top, 4, 17);
    let pin = s.at("textDocument/hover", &top, 4, 8);
    let a = s.run();
    let places = |id| -> Vec<_> { a.result(id).as_array().unwrap().iter().map(place).collect() };
    assert_eq!(
        places(subckt),
        [at("cells.inc", 0, 8, 11), at("top.sp", 4, 16, 19)]
    );
    // `vdd_v` is defined on line 4 and read by `half` on the same line
    assert_eq!(
        places(param),
        [at("top.sp", 3, 7, 12), at("top.sp", 3, 23, 28)]
    );
    let text = a.result(hover)["contents"]["value"].as_str().unwrap();
    assert!(text.contains(".subckt inv a y vdd vss wn=1u"), "{text}");
    let text = a.result(pin)["contents"]["value"].as_str().unwrap();
    assert!(text.starts_with("pin 2 of `inv`: port `y`"), "{text}");
}

#[test]
fn a_file_opened_for_itself_finds_the_names_of_the_deck_that_reads_it() {
    let folder = Folder::new("two_decks");
    let (top, cells, models) = (
        folder.uri("top.sp"),
        folder.uri("cells.inc"),
        folder.uri("models.lib"),
    );
    let mut s = Session::default();
    s.open(&top, TOP);
    s.open(&cells, CELLS);
    s.open(&models, MODELS);
    // `nch` of `mn`: no file that `cells.inc` reads defines it
    let model = s.at("textDocument/definition", &cells, 1, 16);
    let port = s.at("textDocument/definition", &cells, 1, 5);
    let default = s.at("textDocument/definition", &cells, 2, 22);
    let uses = s.at("textDocument/references", &cells, 0, 9);
    let symbols = s.request(
        "textDocument/documentSymbol",
        json!({"textDocument": {"uri": models}}),
    );
    let folds = s.request(
        "textDocument/foldingRange",
        json!({"textDocument": {"uri": models}}),
    );
    let a = s.run();
    assert_eq!(place(a.result(model)).0, "models.lib");
    assert_eq!(place(a.result(port)), at("cells.inc", 0, 12, 13));
    assert_eq!(place(a.result(default)), at("cells.inc", 0, 24, 26));
    // the uses of a subckt of `cells.inc` are in the deck that reads it
    let places: Vec<_> = a
        .result(uses)
        .as_array()
        .unwrap()
        .iter()
        .map(place)
        .collect();
    assert_eq!(places, [at("cells.inc", 0, 8, 11), at("top.sp", 4, 16, 19)]);
    // the sections of a library file are in its outline
    let outline = a.result(symbols).as_array().unwrap();
    let names: Vec<&str> = outline
        .iter()
        .map(|s| s["name"].as_str().unwrap())
        .collect();
    assert_eq!(names, ["lib tt", "lib ff"]);
    assert_eq!(outline[0]["children"][1]["name"], "pch");
    assert_eq!(outline[0]["children"][1]["range"]["start"]["line"], 2);
    assert_eq!(
        a.result(folds),
        &json!([{"startLine": 0, "endLine": 2}, {"startLine": 4, "endLine": 5}])
    );
    assert_eq!(a.diagnostics(&cells), &json!([]));
}

#[test]
fn the_text_in_the_editor_is_read_not_the_file() {
    let folder = Folder::new("buffer");
    let (top, cells) = (folder.uri("top.sp"), folder.uri("cells.inc"));
    let mut s = Session::default();
    s.open(&top, TOP);
    // the editor holds `cells.inc` with one line more at its start
    let edited = format!("* a new first line\n{CELLS}");
    s.open(&cells, &edited);
    s.send(json!({"jsonrpc": "2.0", "method": "textDocument/didChange",
        "params": {"textDocument": {"uri": top},
            "contentChanges": [{"text": TOP.replace("r9 a\n", "")}]}}));
    let callee = s.at("textDocument/definition", &top, 4, 17);
    let a = s.run();
    assert_eq!(place(a.result(callee)), at("cells.inc", 1, 8, 11));
    assert_eq!(a.diagnostics(&top), &json!([]));
}

/// VS Code gives no extension a file of more than 50 MB: its extension
/// names the file, the server reads it from the disk, and a definition is
/// asked for by its name, since there is no position to give.
#[test]
fn a_file_that_the_editor_does_not_give_is_read_from_the_disk() {
    let folder = Folder::new("from_disk");
    let (top, cells) = (folder.uri("top.sp"), folder.uri("cells.inc"));
    let file = |uri: &str| json!({"textDocument": {"uri": uri}});
    let named = |s: &mut Session, uri: &str, name: &str| {
        s.request(
            "hspiceNetlist/definitionOfName",
            json!({"textDocument": {"uri": uri}, "name": name}),
        )
    };
    let places = |result: &Value| -> Vec<(String, u64, u64, u64)> {
        assert_eq!(result["reading"], json!(false), "{result}");
        let locations = result["locations"].as_array().unwrap();
        locations.iter().map(place).collect()
    };
    let mut s = Session::default();
    // before the file is named, nothing is known of it
    let unknown = named(&mut s, &top, "inv");
    s.send(json!({"jsonrpc": "2.0", "method": "hspiceNetlist/openFile", "params": file(&top)}));
    let subckt = named(&mut s, &top, "INV");
    let nested = named(&mut s, &top, "local");
    let model = named(&mut s, &top, "nch");
    let param = named(&mut s, &top, "half");
    // a parameter of two levels: the top level has none of this name
    let default = named(&mut s, &top, "wn");
    let none = named(&mut s, &top, "nosuch");
    // the document answers the other requests too
    let callee = s.at("textDocument/definition", &top, 4, 17);
    // sent again for a file that did not change: nothing is read again
    s.send(json!({"jsonrpc": "2.0", "method": "hspiceNetlist/openFile", "params": file(&top)}));
    let again = named(&mut s, &top, "inv");
    let a = s.run();

    let empty = json!({"reading": false, "locations": [], "more": false});
    assert_eq!(a.result(unknown), &empty);
    assert_eq!(places(a.result(subckt)), [at("cells.inc", 0, 8, 11)]);
    assert_eq!(
        a.result(subckt)["locations"][0]["text"],
        json!(".subckt inv a y vdd vss wn=1u")
    );
    assert_eq!(places(a.result(nested)), [at("top.sp", 7, 8, 13)]);
    assert_eq!(places(a.result(model)), [at("models.lib", 1, 7, 10)]);
    assert_eq!(places(a.result(param)), [at("top.sp", 3, 17, 21)]);
    assert_eq!(places(a.result(default)), [at("cells.inc", 0, 24, 26)]);
    assert_eq!(a.result(none), &empty);
    assert_eq!(place(a.result(callee)), at("cells.inc", 0, 8, 11));
    assert_eq!(places(a.result(again)), [at("cells.inc", 0, 8, 11)]);
    // its diagnostics are published as those of an open document
    assert!(
        a.diagnostics(&top)
            .as_array()
            .is_some_and(|d| !d.is_empty())
    );

    // closed: the deck is gone, and the diagnostics are taken back. A file
    // that was not named is not closed.
    let mut live = Live::start();
    live.notify("hspiceNetlist/openFile", file(&top));
    live.parsed(&top);
    live.notify("hspiceNetlist/closeFile", file(&cells));
    let kept = live.request(
        "hspiceNetlist/definitionOfName",
        json!({"textDocument": {"uri": top}, "name": "inv"}),
    );
    live.notify("hspiceNetlist/closeFile", file(&top));
    let closed = live.request(
        "hspiceNetlist/definitionOfName",
        json!({"textDocument": {"uri": top}, "name": "inv"}),
    );
    let a = live.end();
    assert_eq!(places(a.result(kept)), [at("cells.inc", 0, 8, 11)]);
    assert_eq!(a.result(closed), &empty);
    assert_eq!(a.diagnostics(&top), &json!([]));
}

/// A name with a definition in many levels: all of them, to a limit.
#[test]
fn a_name_of_many_levels_gives_its_first_definitions() {
    let dir = std::env::temp_dir().join(format!("netlist_lsp_named_{}", std::process::id()));
    fs::create_dir_all(&dir).unwrap();
    let mut text = String::from(
        "* many cells\n.model nch.1 nmos lmin=0 lmax=1u\n.model nch.2 nmos lmin=1u lmax=9u\n",
    );
    for k in 0..80 {
        writeln!(text, ".subckt c{k} a b wn=1u\nm1 a b a a nch w=wn\n.ends").unwrap();
    }
    fs::write(dir.join("cells.sp"), &text).unwrap();
    let uri = uri::from_path(&dir.join("cells.sp"));
    let mut s = Session::default();
    s.send(json!({"jsonrpc": "2.0", "method": "hspiceNetlist/openFile",
        "params": {"textDocument": {"uri": uri}}}));
    let ask = |s: &mut Session, name: &str| {
        s.request(
            "hspiceNetlist/definitionOfName",
            json!({"textDocument": {"uri": uri}, "name": name}),
        )
    };
    let (param, bins) = (ask(&mut s, "wn"), ask(&mut s, "nch"));
    let a = s.run();
    fs::remove_dir_all(&dir).unwrap();
    // each subckt has a default `wn`
    let found = a.result(param);
    assert_eq!(found["locations"].as_array().unwrap().len(), 50);
    assert_eq!(found["more"], json!(true));
    assert_eq!(found["locations"][1]["range"]["start"]["line"], json!(6));
    // a model with bins: the cards of the bins
    let found = a.result(bins);
    let lines: Vec<&Value> = found["locations"]
        .as_array()
        .unwrap()
        .iter()
        .map(|l| &l["range"]["start"]["line"])
        .collect();
    assert_eq!(lines, [&json!(1), &json!(2)]);
    assert_eq!(found["more"], json!(false));
}

/// Every deck of `golden/cases` opens, and every third column of each of
/// its lines answers the four requests about a position, with no failure
/// of the server.
#[test]
fn the_golden_decks_answer_at_every_place() {
    let cases = Path::new(env!("CARGO_MANIFEST_DIR")).join("../golden/cases");
    let mut s = Session::default();
    let mut asked = Vec::new();
    let mut decks = 0;
    let mut folders: Vec<_> = fs::read_dir(cases)
        .unwrap()
        .map(|e| e.unwrap().path())
        .collect();
    folders.sort();
    for folder in folders {
        let deck = uri::canonical(&folder.join("deck.sp"));
        let Ok(bytes) = fs::read(&deck) else { continue };
        let text = String::from_utf8_lossy(&bytes).into_owned();
        let uri = uri::from_path(&deck);
        s.open(&uri, &text);
        decks += 1;
        for (line, content) in text.lines().enumerate() {
            for character in (0..content.len() as u32 + 1).step_by(3) {
                for method in ["definition", "references", "hover", "declaration"] {
                    let method = format!("textDocument/{method}");
                    asked.push(s.at(&method, &uri, line as u32, character));
                }
            }
        }
        let document = json!({"textDocument": {"uri": uri}});
        asked.push(s.request("textDocument/documentSymbol", document.clone()));
        asked.push(s.request("textDocument/foldingRange", document));
    }
    assert!(decks > 200, "{decks} decks");
    let a = s.run();
    let failed: Vec<_> = a.0.iter().filter(|m| m.get("error").is_some()).collect();
    assert!(failed.is_empty(), "{:?}", failed.first());
    let answered = a.0.iter().filter(|m| m.get("id").is_some()).count();
    assert_eq!(answered, asked.len());
}

/// A diagnostic marks the word that it is about, not the whole statement.
#[test]
fn a_diagnostic_marks_the_wrong_word() {
    let deck = "\
* marks
r1 a b 1k extra junk
.param p=1
+ q={p+1}
m1 d g
.foo bar
.param lone
x1 a b nosuch µ ; tail
.end
";
    let folder = Folder::new("marks");
    let path = folder.0.join("marks.sp");
    fs::write(&path, deck).unwrap();
    let uri = uri::from_path(&path);
    let mut s = Session::default();
    s.open(&uri, deck);
    let a = s.run();
    let lines: Vec<&str> = deck.lines().collect();
    // the text of a range on one line, counted in UTF-16 units
    let marked = |d: &Value| -> (u64, String) {
        let (start, end) = (&d["range"]["start"], &d["range"]["end"]);
        assert_eq!(start["line"], end["line"], "{d}");
        let line = start["line"].as_u64().unwrap();
        let units: Vec<u16> = lines[line as usize].encode_utf16().collect();
        let (from, to) = (
            start["character"].as_u64().unwrap() as usize,
            end["character"].as_u64().unwrap() as usize,
        );
        (line, String::from_utf16(&units[from..to]).unwrap())
    };
    let found: Vec<(u64, String)> = a
        .diagnostics(&uri)
        .as_array()
        .unwrap()
        .iter()
        .map(marked)
        .collect();
    let at = |line: u64, text: &str| (line, text.to_owned());
    assert_eq!(
        found,
        [
            at(1, "extra"),
            at(3, "{p+1}"),
            // too few nodes: nothing is wrong but the count
            at(4, "m1 d g"),
            at(5, ".foo"),
            at(6, "lone"),
            at(7, ";"),
        ]
    );
    let severities: Vec<&Value> = a
        .diagnostics(&uri)
        .as_array()
        .unwrap()
        .iter()
        .map(|d| &d["severity"])
        .collect();
    assert_eq!(severities, [1, 1, 1, 2, 2, 1]);
}

const VALUES: &str = "\
* values
.param vdd_v=1.8 half='vdd_v/2'
.subckt inv a y wn=1u
mn y a 0 0 nch w='wn*2' l=0.1u
r1 a y 'wn*1e9'
.ends
x1 in out inv wn=2u
x2 in out inv
r1 out 0 'half*1k'
.subckt lone a b k=3
r1 a b 'k*1k'
.ends
.subckt once a b g=2
r1 a b 'g*10'
.ends
x3 in out once
.model nch nmos level=1
.end
";

/// Opens `VALUES` as `values.sp` in a new folder.
fn values_session(name: &str) -> (Folder, String, Session) {
    let folder = Folder::new(name);
    let path = folder.0.join("values.sp");
    fs::write(&path, VALUES).unwrap();
    let uri = uri::from_path(&path);
    let mut s = Session::default();
    s.open(&uri, VALUES);
    (folder, uri, s)
}

/// The text of the hover of the request `id`, after the statement that
/// defines the name
fn values_of(a: &Answers, id: u64) -> String {
    let text = a.result(id)["contents"]["value"].as_str().expect("a hover");
    text.rsplit("---\n\n").next().unwrap().to_owned()
}

#[test]
fn a_hover_gives_the_values_of_a_parameter() {
    let (_folder, uri, mut s) = values_session("param_values");
    let top = s.at("textDocument/hover", &uri, 1, 18);
    let in_subckt = s.at("textDocument/hover", &uri, 3, 20);
    let one_instance = s.at("textDocument/hover", &uri, 13, 8);
    let no_instance = s.at("textDocument/hover", &uri, 10, 8);
    let a = s.run();
    assert_eq!(
        values_of(&a, top),
        "**half** = 900m (0.9) — `vdd_v/2` at values.sp:2"
    );
    // one value for each instance, with the definition that gave it: the
    // `X` line of `x1`, the default of the subckt for `x2`
    assert_eq!(
        values_of(&a, in_subckt),
        "**wn**\n- in `x1`: 2u (2e-6) — `2u` at values.sp:7\n- in `x2`: 1u (1e-6) — `1u` at values.sp:3"
    );
    assert_eq!(
        values_of(&a, one_instance),
        "**g**\n- in `x3`: 2 — `2` at values.sp:13"
    );
    assert_eq!(
        values_of(&a, no_instance),
        "_No open deck instantiates `lone`: these are its values as the top cell, with its defaults._\n\n**k** = 3 — `3` at values.sp:10"
    );
    // the statement that defines the name comes first, as before
    let whole = a.result(in_subckt)["contents"]["value"].as_str().unwrap();
    assert!(
        whole.starts_with("parameter (values.sp:3)\n\n```spice\n.subckt inv a y wn=1u\n```"),
        "{whole}"
    );
}

#[test]
fn a_hover_gives_the_values_of_an_element() {
    let (_folder, uri, mut s) = values_session("element_values");
    let top = s.at("textDocument/hover", &uri, 8, 0);
    let in_subckt = s.at("textDocument/hover", &uri, 3, 0);
    let a = s.run();
    assert_eq!(
        values_of(&a, top),
        "**r1** — resistor\n- `r` = 900 — `half*1k` at values.sp:9"
    );
    assert_eq!(
        values_of(&a, in_subckt),
        "**mn** in `x1` — mosfet, model `nch`\n\
         - `w` = 4u (4e-6) — `wn*2` at values.sp:4\n\
         - `l` = 100n (1e-7) — `0.1u` at values.sp:4\n\n\
         **mn** in `x2` — mosfet, model `nch`\n\
         - `w` = 2u (2e-6) — `wn*2` at values.sp:4\n\
         - `l` = 100n (1e-7) — `0.1u` at values.sp:4"
    );
}

/// The whole document as the range of an `inlayHint` request
fn all_lines(uri: &str) -> Value {
    json!({"textDocument": {"uri": uri},
        "range": {"start": {"line": 0, "character": 0}, "end": {"line": 999, "character": 0}}})
}

/// The hints of an answer as (line, column, label)
fn all_hints(result: &Value) -> Vec<(u64, u64, String)> {
    let hint = |h: &Value| {
        (
            h["position"]["line"].as_u64().unwrap(),
            h["position"]["character"].as_u64().unwrap(),
            h["label"].as_str().unwrap().to_owned(),
        )
    };
    result.as_array().expect("hints").iter().map(hint).collect()
}

/// The values among the hints of an answer (`= 900m`)
fn hints_of(result: &Value) -> Vec<(u64, u64, String)> {
    let mut values = all_hints(result);
    values.retain(|(_, _, label)| label.starts_with('='));
    values
}

/// The port names among the hints of an answer (`a:`)
fn pins_of(result: &Value) -> Vec<(u64, u64, String)> {
    let mut pins = all_hints(result);
    pins.retain(|(_, _, label)| label.ends_with(':'));
    pins
}

/// A value is shown in the text where it is one value: at the top level
/// and in a subckt with one instance; not in `inv` (two instances with
/// two values) and not in `lone` (no instance).
#[test]
fn values_are_shown_in_the_text_where_they_are_one_value() {
    let (_folder, uri, mut s) = values_session("hints");
    let hints = s.request("textDocument/inlayHint", all_lines(&uri));
    let a = s.run();
    assert_eq!(
        hints_of(a.result(hints)),
        [
            (1, 31, "= 900m".to_owned()),
            (8, 18, "= 900".to_owned()),
            (13, 13, "= 20".to_owned()),
        ]
    );
}

/// The values are those of the text in the editor: a change that is not
/// saved is evaluated, and a value computed before the change is not
/// given again.
#[test]
fn the_values_follow_the_text_in_the_editor() {
    let (_folder, uri, mut s) = values_session("edited_values");
    let before = s.at("textDocument/hover", &uri, 1, 18);
    let a = s.run();
    assert!(values_of(&a, before).starts_with("**half** = 900m"));

    let (_folder, uri, mut s) = values_session("edited_values_2");
    s.at("textDocument/hover", &uri, 1, 18);
    s.send(json!({"jsonrpc": "2.0", "method": "textDocument/didChange",
        "params": {"textDocument": {"uri": uri},
            "contentChanges": [{"text": VALUES.replace("vdd_v=1.8", "vdd_v=3.3")}]}}));
    let after = s.at("textDocument/hover", &uri, 1, 18);
    let hints = s.request("textDocument/inlayHint", all_lines(&uri));
    let a = s.run();
    assert_eq!(
        values_of(&a, after),
        "**half** = 1.65 — `vdd_v/2` at values.sp:2"
    );
    assert_eq!(hints_of(a.result(hints))[1], (8, 18, "= 1.65k".to_owned()));
}

/// A file opened for itself is evaluated in the deck that reads it: the
/// instances of its subckt, and the parameters of that deck.
#[test]
fn a_file_is_evaluated_in_the_deck_that_reads_it() {
    let folder = Folder::new("reader_values");
    let (top, cells) = (folder.uri("top.sp"), folder.uri("cells.inc"));
    let mut s = Session::default();
    s.open(&top, TOP);
    s.open(&cells, CELLS);
    // `wn` of `mn y a vss vss nch w=wn`
    let wn = s.at("textDocument/hover", &cells, 1, 22);
    let a = s.run();
    assert_eq!(
        values_of(&a, wn),
        "_Evaluated in the deck `top.sp`._\n\n**wn**\n- in `x1`: 2u (2e-6) — `2u` at top.sp:5"
    );
}

/// The editor can ask for no values in the text, and a request that
/// waits can be cancelled.
#[test]
fn hints_can_be_off_and_a_request_can_be_cancelled() {
    let (_folder, uri, mut s) = values_session("options");
    let init = s.request(
        "initialize",
        json!({"initializationOptions": {"inlayHints": false, "pinNames": false}}),
    );
    let hover = s.at("textDocument/hover", &uri, 1, 18);
    s.send(json!({"jsonrpc": "2.0", "method": "$/cancelRequest", "params": {"id": hover}}));
    let a = s.run();
    assert_eq!(a.result(init)["capabilities"]["inlayHintProvider"], false);
    // the request was answered once: cancelled, or with its values when
    // the evaluation was there first
    let answers: Vec<&Value> = a.0.iter().filter(|m| m["id"] == json!(hover)).collect();
    assert_eq!(answers.len(), 1);
    let cancelled = answers[0]["error"]["code"] == -32800;
    assert!(
        cancelled || answers[0]["result"]["contents"].is_object(),
        "{}",
        answers[0]
    );
}

/// The number that `text` writes with a scale letter (`2`, `500m`, `1k`)
fn netlist_expr_number(text: &str) -> Option<f64> {
    let digits = text.trim_end_matches(char::is_alphabetic);
    let scale = match &text[digits.len()..] {
        "" => 1.0,
        "m" => 1e-3,
        "k" => 1e3,
        "meg" => 1e6,
        _ => return None,
    };
    Some(digits.parse::<f64>().ok()? * scale)
}

/// The values of a hover are those that HSPICE gave: for the resistors of
/// the golden decks (`expected.json`, from the listing of HSPICE) whose
/// line the deck has once, the hover over the element gives the measured
/// value on the instance path of the listing.
#[test]
fn the_values_are_those_of_hspice() {
    let cases = Path::new(env!("CARGO_MANIFEST_DIR")).join("../golden/cases");
    let mut s = Session::default();
    // the request, the case, the path of the resistor and its value
    let mut asked: Vec<(u64, String, String, f64)> = Vec::new();
    let mut folders: Vec<_> = fs::read_dir(cases)
        .unwrap()
        .map(|e| e.unwrap().path())
        .collect();
    folders.sort();
    for folder in folders {
        let deck = uri::canonical(&folder.join("deck.sp"));
        let (Ok(text), Ok(expected)) = (
            fs::read_to_string(&deck),
            fs::read_to_string(folder.join("expected.json")),
        ) else {
            continue;
        };
        let expected: Value = serde_json::from_str(&expected).unwrap();
        let Some(resistors) = expected["resistors"].as_array() else {
            continue;
        };
        let uri = uri::from_path(&deck);
        s.open(&uri, &text);
        for resistor in resistors {
            let (Some(path), Some(value)) = (resistor["path"].as_str(), resistor["value"].as_f64())
            else {
                continue;
            };
            let name = path.rsplit('.').next().unwrap();
            let lines: Vec<usize> = text
                .lines()
                .enumerate()
                .filter(|(_, l)| {
                    l.split_whitespace()
                        .next()
                        .is_some_and(|w| w.eq_ignore_ascii_case(name))
                })
                .map(|(n, _)| n)
                .collect();
            if let [line] = lines[..] {
                let id = s.at("textDocument/hover", &uri, line as u32, 0);
                let case = folder.file_name().unwrap().to_string_lossy().into_owned();
                asked.push((id, case, path.to_owned(), value));
            }
        }
    }
    let a = s.run();
    // the number of the `r` line of a block: the plain number in
    // parentheses when the hover gives one, else the number as written
    let number = |block: &str| -> Option<f64> {
        let value = block.split("`r` = ").nth(1)?.split(" — ").next()?;
        let plain = match value.split_once('(') {
            Some((_, plain)) => plain.trim_end_matches(')'),
            None => value,
        };
        plain.parse().ok()
    };
    let (mut agree, mut explained, mut differ) = (0, 0, Vec::new());
    for (id, case, path, value) in asked {
        let text = a.result(id)["contents"]["value"]
            .as_str()
            .unwrap_or_default();
        let scope = path.rsplit_once('.').map_or("", |(scope, _)| scope);
        // the block of the hover for this instance path (the top level has one block)
        let block = if scope.is_empty() {
            Some(text)
        } else {
            text.split("\n\n")
                .find(|b| b.contains(&format!(" in `{scope}`")))
        };
        // (an instance path that is not among the first ones has no block)
        let Some(block) = block else { continue };
        // (the listing of HSPICE gives five digits)
        // (HSPICE lists a resistor in an instance with `m` as the value of
        // the parallel ones together: r / m)
        let m = block
            .split("on this path `m` = ")
            .nth(1)
            .and_then(|m| netlist_expr_number(m.split(' ').next()?));
        let same = number(block)
            .map(|n| n / m.unwrap_or(1.0))
            .is_some_and(|n| (n - value).abs() <= 1e-4 * value.abs());
        if same {
            agree += 1;
        } else if block.contains("caveat: ") || block.contains("no value: ") {
            // the value as written, with the reason: a temperature
            // coefficient, an `m` on the path, a `.prot` region, …
            explained += 1;
        } else {
            differ.push(format!("{case} {path} = {value}: {block}"));
        }
    }
    assert!(differ.is_empty(), "{differ:#?}");
    assert!(
        agree > 550 && explained < 50,
        "{agree} agree, {explained} explained"
    );
}

// A deck with the forms of a real one: a library with bins, a file of
// cells, nodes and keys that have the names of parameters. A `<n>` marks a
// place that the test below asks about.
const REAL_TOP: &str = "\
* real deck
.option post
.param vdd=1.8 w=5u
.include 'cells.inc'
.lib 'pdk.lib' tt
.global vdd! gnd!
vsup <1>vdd 0 <2>vdd
x1 in mid vdd 0 inv <3>wn=2u
x2 <4>mid out vdd 0 inv
+ <5>wn='<6>w*2'
xb out tie buf2
m9 out in 0 0 <7>nch <8>w=<9>w l=0.1u
r1 <10>out 0 'vdd*1k'
c1 out 0 1p
.subckt buf2 a y
xa a m <11>vdd 0 inv
xb m y vdd 0 inv wn=3u
.ends <12>buf2
<13>x9 in out nosuch
.end
";
const REAL_CELLS: &str = "\
.subckt inv a y vdd vss wn=1u lp=0.1u
mp y a vdd vdd pch <20>w='wn*2' l=<21>lp
mn y <22>a vss vss nch w=wn l=lp
.ends <23>inv
";
const REAL_PDK: &str = "\
.lib tt
.param tox=2n
.model nch.1 nmos level=54 lmin=0 lmax=1u <30>tox=<31>tox
.model nch.2 nmos level=54 lmin=1u lmax=10u tox=tox
.model pch pmos level=54
.endl tt
";

/// The marks of a text: the number, the line and the column of each
type Marks = Vec<(u32, u32, u32)>;

/// The text without its `<n>` marks, and the place of each
fn marks(text: &str) -> (String, Marks) {
    let mut out = String::new();
    let mut found = Vec::new();
    for (line_no, line) in text.split_inclusive('\n').enumerate() {
        let mut rest = line;
        let mut col = 0;
        while let Some(at) = rest.find('<') {
            let end = rest[at..].find('>').map(|e| at + e);
            match end.and_then(|e| rest[at + 1..e].parse::<u32>().ok().map(|n| (e, n))) {
                Some((e, n)) => {
                    out.push_str(&rest[..at]);
                    col += at as u32;
                    found.push((n, line_no as u32, col));
                    rest = &rest[e + 1..];
                }
                None => {
                    out.push_str(&rest[..=at]);
                    col += at as u32 + 1;
                    rest = &rest[at + 1..];
                }
            }
        }
        out.push_str(rest);
    }
    (out, found)
}

/// What the server answers at each mark of the three files of the real
/// deck (see [`answers_at_marks`])
fn real_deck_answers() -> std::collections::HashMap<u32, (String, String, String)> {
    let files = [
        ("top.sp", REAL_TOP),
        ("cells.inc", REAL_CELLS),
        ("pdk.lib", REAL_PDK),
    ];
    answers_at_marks("real_deck", &files)
}

/// What the server answers at each mark of the files `files` (name and
/// text with marks), written to a new folder and all opened: the places
/// of the definition and of the references, as `file:line:column` (line
/// from 1), and the hover.
fn answers_at_marks(
    name: &str,
    files: &[(&str, &str)],
) -> std::collections::HashMap<u32, (String, String, String)> {
    let folder = Folder::new(name);
    let texts: Vec<(String, Marks)> = files.iter().map(|(_, t)| marks(t)).collect();
    for ((name, _), (text, _)) in files.iter().zip(&texts) {
        fs::write(folder.0.join(name), text).unwrap();
    }
    let mut s = Session::default();
    let mut asked = Vec::new();
    for ((name, _), (text, places)) in files.iter().zip(&texts) {
        let uri = folder.uri(name);
        s.open(&uri, text);
        for (mark, line, column) in places {
            let ids = ["definition", "references", "hover"].map(|method| {
                s.request(
                    &format!("textDocument/{method}"),
                    json!({"textDocument": {"uri": uri},
                        "position": {"line": line, "character": column},
                        "context": {"includeDeclaration": false}}),
                )
            });
            asked.push((*mark, ids));
        }
    }
    let a = s.run();
    let places = |result: &Value| -> String {
        let one = |l: &Value| {
            let (file, line, column, _) = place(l);
            format!("{file}:{}:{column}", line + 1)
        };
        match result {
            Value::Null => String::new(),
            Value::Array(all) => all.iter().map(one).collect::<Vec<_>>().join(" "),
            single => one(single),
        }
    };
    asked
        .into_iter()
        .map(|(mark, [definition, references, hover])| {
            let hover = a.result(hover)["contents"]["value"]
                .as_str()
                .unwrap_or_default();
            (
                mark,
                (
                    places(a.result(definition)),
                    places(a.result(references)),
                    hover.to_owned(),
                ),
            )
        })
        .collect()
}

/// A word of an element is read by its place on the line, not by its
/// name: a node is a net also when a parameter has its name, the key of
/// a device parameter is not a `.param`, the key of an `X` line is a
/// parameter of the subckt, and a model name finds the cards of its bins.
#[test]
fn a_word_is_read_by_its_place_on_the_line() {
    let answers = real_deck_answers();
    let definition = |mark: u32| answers[&mark].0.as_str();
    let references = |mark: u32| answers[&mark].1.as_str();
    let hover = |mark: u32| answers[&mark].2.as_str();
    // `vsup vdd 0 vdd`: the first `vdd` is a net, the last one the
    // parameter
    assert_eq!(definition(1), "");
    assert_eq!(hover(1), "");
    // (its uses go on in the subckt that an `X` line gives it to)
    assert_eq!(
        references(1),
        "top.sp:7:5 top.sp:8:10 top.sp:9:11 cells.inc:2:7 cells.inc:2:11"
    );
    assert_eq!(definition(2), "top.sp:3:7");
    assert_eq!(references(2), "top.sp:7:11 top.sp:13:10");
    // `wn=` of an `X` line, also on its `+` line: the parameter of `inv`,
    // and the hover gives what the line passes
    assert_eq!(definition(3), "cells.inc:1:24");
    assert_eq!(definition(5), "cells.inc:1:24");
    assert!(
        hover(3).ends_with("**x1** — instance\n- `wn` = 2u (2e-6) — `2u` at top.sp:8"),
        "{}",
        hover(3)
    );
    assert!(
        hover(5).ends_with("**x2** — instance\n- `wn` = 10u (1e-5) — `w*2` at top.sp:10"),
        "{}",
        hover(5)
    );
    assert_eq!(
        references(3),
        "top.sp:8:20 top.sp:10:2 top.sp:17:17 cells.inc:2:22 cells.inc:3:21"
    );
    // `m9 ... nch w=w`: the model with bins, the key of the device, and
    // the parameter in the value
    assert_eq!(definition(7), "pdk.lib:3:7 pdk.lib:4:7");
    assert!(hover(7).contains("The first of 2 cards"), "{}", hover(7));
    assert_eq!(references(7), "top.sp:12:14 cells.inc:3:15");
    assert_eq!(definition(8), "");
    assert!(
        hover(8).starts_with("**m9** — mosfet, model `nch`\n- `w` = 5u"),
        "{}",
        hover(8)
    );
    assert_eq!(definition(9), "top.sp:3:15");
    // the uses of `.param w` are the values that read it, not the `w=`
    // keys of the devices
    assert_eq!(references(9), "top.sp:10:6 top.sp:12:20");
    assert_eq!(references(6), "top.sp:10:6 top.sp:12:20");
    // a net of the top level: no definition, and every place that
    // connects it; then where it goes on below: `a` of `buf2` (by `xb`)
    // and from there `a` of `inv`, and `y` of `inv` (by `x2`)
    assert_eq!(definition(10), "");
    assert_eq!(
        references(10),
        "top.sp:9:7 top.sp:11:3 top.sp:12:3 top.sp:13:3 top.sp:14:3 top.sp:19:6 \
         top.sp:16:3 cells.inc:2:5 cells.inc:3:5 cells.inc:2:3 cells.inc:3:3"
    );
    // a pin of an `X` line: the definition is the port of the subckt, the
    // references are the net where the line is, and below it
    assert_eq!(definition(4), "cells.inc:1:12");
    assert_eq!(
        references(4),
        "top.sp:8:6 top.sp:9:3 cells.inc:2:5 cells.inc:3:5 cells.inc:2:3 cells.inc:3:3"
    );
    assert_eq!(
        references(11),
        "top.sp:16:7 top.sp:17:7 cells.inc:2:7 cells.inc:2:11"
    );
    // a port: its net in the body, and the pins that connect it
    assert_eq!(definition(22), "cells.inc:1:12");
    assert_eq!(
        references(22),
        "cells.inc:2:5 cells.inc:3:5 top.sp:8:3 top.sp:9:3 top.sp:16:3 top.sp:17:3"
    );
    // the keys of a device and of a `.model` card are no parameters
    assert_eq!(definition(20), "");
    assert!(
        hover(20).contains("**mp** in `x1` — mosfet, model `pch`"),
        "{}",
        hover(20)
    );
    assert_eq!(definition(30), "");
    assert_eq!(hover(30), "");
    assert_eq!(definition(31), "pdk.lib:2:7");
    assert_eq!(references(31), "pdk.lib:3:46 pdk.lib:4:48");
    // names after `.ends`, and a subckt default read in the body
    assert_eq!(definition(12), "top.sp:15:8");
    assert_eq!(definition(23), "cells.inc:1:8");
    assert_eq!(definition(21), "cells.inc:1:30");
}

/// A statement that a `\` at the end of a line continues: the places on
/// its later lines are those of the editor, in both directions.
#[test]
fn a_backslash_continued_line_keeps_its_places() {
    let deck = "\
* joined lines
.param half='1.8/2'
.subckt inv a y
r1 a y \\
  'half*1k'
.ends
x1 in out \\
  inv
r9 a b 1k \\
 extra
r2 in 0 'half*2k'
.end
";
    let folder = Folder::new("joined");
    let path = folder.0.join("joined.sp");
    fs::write(&path, deck).unwrap();
    let uri = uri::from_path(&path);
    let mut s = Session::default();
    s.open(&uri, deck);
    // `inv` and `half` on the lines after the `\`
    let callee = s.at("textDocument/definition", &uri, 7, 3);
    let param = s.at("textDocument/definition", &uri, 4, 5);
    let hover = s.at("textDocument/hover", &uri, 4, 5);
    let after = s.at("textDocument/definition", &uri, 10, 10);
    let hints = s.request("textDocument/inlayHint", all_lines(&uri));
    let a = s.run();
    assert_eq!(place(a.result(callee)), at("joined.sp", 2, 8, 11));
    assert_eq!(place(a.result(param)), at("joined.sp", 1, 7, 11));
    assert!(values_of(&a, hover).contains("in `x1`: 900m"));
    // the lines after the statement are not moved
    assert_eq!(place(a.result(after)), at("joined.sp", 1, 7, 11));
    // the value of `r1` is shown after it on its own line, and the wrong
    // word of `r9` is marked where it stands
    assert_eq!(
        hints_of(a.result(hints)),
        [
            (1, 19, "= 900m".to_owned()),
            (4, 11, "= 900".to_owned()),
            (10, 17, "= 1.8k".to_owned()),
        ]
    );
    let marks = a.diagnostics(&uri).as_array().unwrap();
    assert_eq!(marks.len(), 1);
    assert_eq!(
        marks[0]["range"],
        json!({"start": {"line": 9, "character": 1}, "end": {"line": 9, "character": 6}})
    );
}

/// A folder that the editor reaches through a link: the answers name the
/// files as the editor does (the diagnostics of the document, the file of
/// a definition), not by the path that the link leads to.
#[cfg(unix)]
#[test]
fn the_answers_name_the_files_as_the_editor_does() {
    let folder = Folder::new("linked");
    let link = folder.0.with_file_name(format!(
        "{}_link",
        folder.0.file_name().unwrap().to_string_lossy()
    ));
    let _ = fs::remove_file(&link);
    std::os::unix::fs::symlink(&folder.0, &link).unwrap();
    let top = uri::from_path(&link.join("top.sp"));
    let cells = uri::from_path(&link.join("cells.inc"));
    let mut s = Session::default();
    s.open(&top, TOP);
    let callee = s.at("textDocument/definition", &top, 4, 17);
    // an include written with `..` in its path
    let link_name = link.file_name().unwrap().to_string_lossy();
    let dotted = TOP.replace("'cells.inc'", &format!("'../{link_name}/./cells.inc'"));
    s.send(json!({"jsonrpc": "2.0", "method": "textDocument/didChange",
        "params": {"textDocument": {"uri": top}, "contentChanges": [{"text": dotted}]}}));
    let through_dots = s.at("textDocument/definition", &top, 4, 17);
    // once the included file is open, it has the name of its document
    s.open(&cells, CELLS);
    let uses = s.at("textDocument/references", &cells, 0, 9);
    let a = s.run();
    fs::remove_file(&link).unwrap();
    assert_eq!(a.result(callee)["uri"], json!(cells));
    assert_eq!(a.diagnostics(&top).as_array().unwrap().len(), 1);
    // (the `.` and `..` parts of the path are removed)
    assert_eq!(a.result(through_dots)["uri"], json!(cells));
    let uris: Vec<&Value> = a
        .result(uses)
        .as_array()
        .unwrap()
        .iter()
        .map(|l| &l["uri"])
        .collect();
    assert_eq!(uris, [&json!(cells), &json!(top)]);
    // nothing is said about the path that the link leads to
    let real = format!("{}/", uri::from_path(&folder.0));
    assert!(!a.0.iter().any(|m| m.to_string().contains(&real)), "{real}");
}

/// Subckts that call each other (a slip of the hand, and HSPICE rejects
/// the deck): the search for the instances of a subckt ends, and the
/// requests are answered.
#[test]
fn subckts_that_call_each_other_do_not_hold_up_an_answer() {
    // each of the eight subckts calls the next one four times, and the
    // last one calls the first
    let mut deck = String::from("* a call cycle\n");
    for k in 0..8 {
        deck.push_str(&format!(".subckt c{k} a b p=1\n"));
        for call in 0..4 {
            deck.push_str(&format!("x{call} a b c{} p='p*2'\n", (k + 1) % 8));
        }
        deck.push_str("r1 a b 'p*1k'\n.ends\n");
    }
    deck.push_str("xtop in out c0\n.end\n");
    let folder = Folder::new("cycle");
    let path = folder.0.join("cycle.sp");
    fs::write(&path, &deck).unwrap();
    let uri = uri::from_path(&path);
    let mut s = Session::default();
    s.open(&uri, &deck);
    let hover = s.at("textDocument/hover", &uri, 6, 8);
    let hints = s.request("textDocument/inlayHint", all_lines(&uri));
    let started = std::time::Instant::now();
    let a = s.run();
    assert!(
        started.elapsed() < std::time::Duration::from_secs(4),
        "{:?}",
        started.elapsed()
    );
    assert!(a.result(hover)["contents"]["value"].is_string());
    assert!(a.result(hints).is_array());
}

// A deck with a `.param` function, nested and repeated definitions, an
// `.if` block, a nested `.lib` section, output variables and an `.alter`
// block.
const FORMS_TOP: &str = "\
* forms
.param x=5 a=1 b=2
.param f(x,y)='<1>x*<2>y+<3>a'
.param g='<4>f(a,<5>b)'
.subckt outer p q k=1
.param loc='<6>k*2'
.subckt inner p q
r1 <7>p q '<8>loc*<9>k'
.ends inner
xi p q <10>inner
r2 p q 1
.ends outer
.subckt dup a b
r1 a b 1
.ends
.subckt dup a b
r1 a b 2
.ends
xd 1 0 <11>dup
xo 1 0 outer
.if (<12>a > <13>b)
r3 1 0 '<14>g'
.param cond=1
.elseif (a == 1)
r3 1 0 2
.endif
r4 1 0 '<15>cond'
.lib 'forms.lib' top
r5 1 0 '<16>deep'
.model <17>rm r
r6 1 0 <18>rm 1k
.ic v(<19>out)=1
.print v(<20>a)
e1 out 0 vol='v(<21>a)*<22>b'
.alter
.param a=3
r7 1 0 '<23>a'
.end
";
const FORMS_LIB: &str = "\
.lib top
.lib 'forms.lib' sub
.param t='<30>deep*2'
.endl top
.lib sub
.param deep=7
.endl sub
";

/// A name is read where it stands: an argument of a function in its
/// body, a node in an output variable, a definition of an `.alter` block
/// only inside that block.
#[test]
fn a_name_is_read_where_it_stands() {
    let files = [("forms.sp", FORMS_TOP), ("forms.lib", FORMS_LIB)];
    let answers = answers_at_marks("forms", &files);
    let definition = |mark: u32| answers[&mark].0.as_str();
    let hover = |mark: u32| answers[&mark].2.as_str();
    // `.param f(x,y)='x*y+a'`: `x` and `y` are the arguments, not the
    // `.param x` of the deck; `a` is the parameter
    assert_eq!(definition(1), "forms.sp:3:9");
    assert_eq!(definition(2), "forms.sp:3:11");
    assert!(
        hover(1).starts_with("argument of the function"),
        "{}",
        hover(1)
    );
    assert_eq!(definition(4), "forms.sp:3:7");
    assert_eq!(definition(5), "forms.sp:2:15");
    // `.alter` defines `a` again on line 36: the first run finds its own
    // definition, the block finds the new one; the value is that of the
    // first run, with the caveat
    for first_run in [3, 12] {
        assert_eq!(definition(first_run), "forms.sp:2:11", "mark {first_run}");
    }
    assert_eq!(definition(23), "forms.sp:36:7");
    assert!(
        hover(23).contains("**a** = 1") && hover(23).contains("changed by .alter #1"),
        "{}",
        hover(23)
    );
    // `a` of `v(a)` is a node, in a command and in an expression
    for node in [19, 20, 21] {
        assert_eq!(definition(node), "", "mark {node}");
        assert_eq!(hover(node), "", "mark {node}");
    }
    assert_eq!(definition(22), "forms.sp:2:15");
    // nested definitions: the body of `inner` reads the parameters of
    // `outer`, and its own ports
    assert_eq!(definition(7), "forms.sp:7:14");
    assert_eq!(definition(8), "forms.sp:6:7");
    assert_eq!(definition(9), "forms.sp:5:18");
    assert!(
        hover(8).ends_with("**loc**\n- in `xo.xi`: 2 — `k*2` at forms.sp:6"),
        "{}",
        hover(8)
    );
    assert_eq!(definition(10), "forms.sp:7:8");
    // a name defined twice: the last definition
    assert_eq!(definition(11), "forms.sp:16:8");
    // an `.if` block: its conditions, and what a branch defines
    assert_eq!(definition(13), "forms.sp:2:15");
    assert_eq!(definition(15), "forms.sp:23:7");
    assert!(hover(14).contains("**g** = 3"), "{}", hover(14));
    // a section that a section loads
    assert_eq!(definition(16), "forms.lib:6:7");
    assert_eq!(definition(30), "forms.lib:6:7");
    assert!(
        hover(30).ends_with("**deep** = 7 — `7` at forms.lib:6"),
        "{}",
        hover(30)
    );
    assert_eq!(definition(18), "forms.sp:30:7");
}

/// What the parser could not read in an included file is shown while
/// only the deck that includes it is open, and taken back when the file
/// is mended or the deck is closed.
#[test]
fn the_faults_of_an_included_file_are_shown() {
    let folder = Folder::new("included_faults");
    let (top, cells) = (folder.uri("top.sp"), folder.uri("cells.inc"));
    let bad = format!("{CELLS}r9 a b 1k extra junk\n");
    fs::write(folder.0.join("cells.inc"), &bad).unwrap();
    let published = |messages: &[Value], uri: &str| -> Vec<usize> {
        messages
            .iter()
            .filter(|m| {
                m["method"] == "textDocument/publishDiagnostics" && m["params"]["uri"] == uri
            })
            .map(|m| m["params"]["diagnostics"].as_array().unwrap().len())
            .collect()
    };
    // only the deck is open: the fault of `cells.inc` is published for it
    let mut s = Session::default();
    s.open(&top, TOP);
    let a = s.run();
    assert_eq!(published(&a.0, &cells), [1]);
    let fault = &a.diagnostics(&cells)[0];
    assert_eq!(fault["range"]["start"], json!({"line": 4, "character": 10}));
    assert!(
        fault["message"].as_str().unwrap().contains("(`extra`)"),
        "{fault}"
    );

    // the file is opened and mended in the editor, then the deck is closed
    let document = |uri: &str| json!({"textDocument": {"uri": uri}});
    let mut s = Live::start();
    s.notify(
        "textDocument/didOpen",
        json!({"textDocument": {"uri": top, "text": TOP}}),
    );
    s.parsed(&top);
    s.notify(
        "textDocument/didOpen",
        json!({"textDocument": {"uri": cells, "text": bad}}),
    );
    s.parsed(&cells);
    s.parsed(&top);
    s.notify(
        "textDocument/didChange",
        json!({"textDocument": {"uri": cells}, "contentChanges": [{"text": CELLS}]}),
    );
    s.parsed(&cells);
    s.parsed(&top);
    s.notify("textDocument/didClose", document(&cells));
    s.parsed(&top);
    s.notify("textDocument/didClose", document(&top));
    let a = s.end();
    let counts = published(&a.0, &cells);
    // by the deck; by its own document, with the fault and without; then
    // again by the deck, which reads the file on the disk once the
    // document is closed; and taken back with the deck
    assert_eq!(counts.first(), Some(&1));
    assert!(counts.contains(&0));
    assert_eq!(counts[counts.len() - 2..], [1, 0], "{counts:?}");
}

/// A deck of `cells` subckts, and a call of one of them in its last line
/// but one: large enough that its parse takes a time that an editor
/// notices.
fn large_deck(cells: usize) -> String {
    let mut text = String::from("* a large deck\n");
    for n in 0..cells {
        writeln!(text, ".subckt cell{n} a b\nr1 a b 1k\nr2 a b 2k\n.ends").unwrap();
    }
    text.push_str("x1 a b cell7\n.end\n");
    text
}

#[test]
fn an_answer_is_of_the_text_as_it_is_now() {
    let folder = Folder::new("current_text");
    let top = folder.uri("top.sp");
    let cells = 150_000;
    let text = large_deck(cells);
    // the line of `x1`, and the line of `.subckt cell7`
    let (call, header) = (1 + 4 * cells as u32, 1 + 4 * 7_u32);
    let mut s = Session::default();
    s.open(&top, &text);
    let before = s.at("textDocument/definition", &top, call, 9);
    // three lines more at the top, not saved
    let changed = format!("* one\n* two\n* three\n{text}");
    s.send(json!({"jsonrpc": "2.0", "method": "textDocument/didChange",
        "params": {"textDocument": {"uri": top}, "contentChanges": [{"text": changed}]}}));
    let after = s.at("textDocument/definition", &top, call + 3, 9);
    let a = s.run();
    assert_eq!(place(a.result(after)).1, u64::from(header + 3));
    // (the request before the change is answered too, with the deck of
    // the text that the editor has now)
    assert!(a.0.iter().any(|m| m["id"] == json!(before)));
}

const RCL: &str = "\
* the word after the nodes of an R, C or L line
.param rval=1k
.model <1>rmod r rsh=100
.model cmod c cj=1m
r1 a b <2>rmod l=1u w=1u
c1 a 0 <3>cmod l=1u w=1u
r2 a b <4>rval
r3 a b 'rval*2'
.end
";

/// A word after the nodes of an R, C or L line is a model when a `.model`
/// card of that name is visible, else a value (netlist-query reads the
/// line so: golden `res_model`).
#[test]
fn a_word_after_the_nodes_of_a_resistor_is_a_model_or_a_value() {
    let answers = answers_at_marks("rcl", &[("rcl.sp", RCL)]);
    assert_eq!(answers[&2].0, "rcl.sp:3:7");
    assert!(answers[&2].2.starts_with("model"), "{}", answers[&2].2);
    assert_eq!(answers[&3].0, "rcl.sp:4:7");
    assert_eq!(answers[&4].0, "rcl.sp:2:7");
    // the line is a use of the model
    assert_eq!(answers[&1].1, "rcl.sp:5:7");
}

/// An entry of the outline covers its statement with the `+` lines (the
/// editor shows the entry of the line of the cursor), and a line starts
/// one fold only.
#[test]
fn a_statement_of_several_lines_is_one_entry_and_one_fold() {
    let folder = Folder::new("several_lines");
    let top = folder.uri("top.sp");
    let text = "\
* outline
.model nch nmos
+ level=1
* note
+ tox=1n
x1 a b
+ inv
.subckt inv a b
r1 a b 1k
.ends
.data d a
+ 1
+ 2
.enddata
.end
";
    let mut s = Session::default();
    s.open(&top, text);
    let document = json!({"textDocument": {"uri": top}});
    let symbols = s.request("textDocument/documentSymbol", document.clone());
    let folds = s.request("textDocument/foldingRange", document);
    let a = s.run();
    let lines: Vec<(&str, u64, u64)> = a
        .result(symbols)
        .as_array()
        .unwrap()
        .iter()
        .map(|s| {
            let line = |end: &str| s["range"][end]["line"].as_u64().unwrap();
            (s["name"].as_str().unwrap(), line("start"), line("end"))
        })
        .collect();
    assert_eq!(lines, [("inv", 7, 10), ("nch", 1, 4), ("x1", 5, 6)]);
    let mut folds: Vec<(u64, u64)> = a
        .result(folds)
        .as_array()
        .unwrap()
        .iter()
        .map(|f| {
            (
                f["startLine"].as_u64().unwrap(),
                f["endLine"].as_u64().unwrap(),
            )
        })
        .collect();
    folds.sort();
    assert_eq!(folds, [(1, 4), (5, 6), (7, 8), (10, 12)]);
}

/// An editor shows a limited number of folds, and of more it keeps the
/// first ones. The server gives no more than the limit: the blocks of
/// the whole text before the statements.
#[test]
fn the_folds_are_chosen_for_the_limit_of_the_editor() {
    let folder = Folder::new("fold_limit");
    let top = folder.uri("top.sp");
    let mut text = String::from("* many cells\n");
    for n in 0..40 {
        writeln!(text, ".subckt cell{n} a b\nr1 a b\n+ 1k\n.ends").unwrap();
    }
    text.push_str(".end\n");
    let starts = |init: Value| -> Vec<u64> {
        let mut s = Session::default();
        s.request("initialize", init);
        s.open(&top, &text);
        let folds = s.request(
            "textDocument/foldingRange",
            json!({"textDocument": {"uri": top}}),
        );
        let a = s.run();
        let mut starts: Vec<u64> = a
            .result(folds)
            .as_array()
            .unwrap()
            .iter()
            .map(|f| f["startLine"].as_u64().unwrap())
            .collect();
        starts.sort();
        starts
    };
    let subckts: Vec<u64> = (0..40).map(|n| 1 + 4 * n).collect();
    // no limit: each subckt and each statement
    assert_eq!(starts(json!({})).len(), 80);
    // the limit that the client prefers: the 40 subckts, to the last one
    let client = json!({"capabilities": {"textDocument": {"foldingRange": {"rangeLimit": 50}}}});
    assert_eq!(starts(client.clone()), subckts);
    // the limit of the editor, which its extension knows, comes first
    let mut editor = client;
    editor["initializationOptions"] = json!({"foldingRangeLimit": 100});
    assert_eq!(starts(editor).len(), 80);
}

const WORDS: &str = "\
test of <1>inv and <2>vdd in the title
.param vdd=1.8 half='vdd/2' $ uses <3>half of <4>vdd
.global <5>vdd gnd
.subckt inv a y vdd
r1 a y 'half*1k' $ <6>vdd is a port here
.ic <7>y=0.9
.ends <8>inv
x1 in out vdd inv
.ic <9>vdd=1.8 out='<10>half'
.nodeset v(<11>vdd)=1
.connect out <12>vdd
.print tran <13>half par('<14>half*2')
+ <17>half
.dc <15>half 0 1 0.1
* <16>half in a comment line
.end
";

/// A word that is not a name of the deck leads nowhere: the text of the
/// title line and of a comment, a node of `.global`, `.ic`, `.nodeset`
/// and `.connect` that has the name of a parameter, a word of an output
/// command that is not in an expression.
#[test]
fn a_word_that_is_no_name_has_no_definition() {
    let answers = answers_at_marks("words", &[("words.sp", WORDS)]);
    let definition = |mark: u32| answers[&mark].0.as_str();
    for no_name in [1, 2, 3, 4, 6, 16] {
        assert_eq!(
            definition(no_name),
            "",
            "mark {no_name}: a title or a comment"
        );
    }
    for node in [5, 9, 11, 12] {
        assert_eq!(definition(node), "", "mark {node}: a node of the top level");
    }
    // a node of `.ic` in a subckt is its port
    assert_eq!(definition(7), "words.sp:4:14");
    assert_eq!(definition(8), "words.sp:4:8");
    // an expression names the parameter, and so does the variable of `.dc`
    for parameter in [10, 14, 15] {
        assert_eq!(definition(parameter), "words.sp:2:15", "mark {parameter}");
    }
    for output in [13, 17] {
        assert_eq!(definition(output), "", "mark {output}: a word of `.print`");
    }
}

const CALLS_TOP: &str = "\
* a tree of cells
.include 'cells.inc'
.subckt buf a y
xa a n inv
xb n y inv
.ends buf
x1 in mid buf
x2 mid out inv wn=2u
x3 out o2 buf
x9 o2 o3 nosuch
.end
";

/// The call tree: what the `X` lines of the top level and of a subckt
/// call, with the number of the lines, and what calls a subckt.
#[test]
fn the_call_tree_lists_what_a_cell_calls_and_what_calls_it() {
    let folder = Folder::new("calls");
    let (top, cells) = (folder.uri("top.sp"), folder.uri("cells.inc"));
    let mut s = Session::default();
    s.open(&top, CALLS_TOP);
    // on a line of the top level; on `buf` of an X line
    let at_top = s.at("textDocument/prepareCallHierarchy", &top, 1, 3);
    let at_buf = s.at("textDocument/prepareCallHierarchy", &top, 6, 11);
    let a = s.run();
    let top_item = a.result(at_top)[0].clone();
    let buf_item = a.result(at_buf)[0].clone();
    assert_eq!(top_item["name"], "top.sp");
    assert_eq!(top_item["detail"], "top level");
    assert_eq!(buf_item["name"], "buf");
    assert_eq!(buf_item["detail"], "a y");
    assert_eq!(
        buf_item["selectionRange"]["start"],
        json!({"line": 2, "character": 8})
    );

    // each call as (name, detail, the lines of its X lines)
    let calls = |answer: &Value, end: &str| -> Vec<(String, String, Vec<u64>)> {
        let list = answer.as_array().unwrap().iter();
        list.map(|call| {
            let lines = call["fromRanges"].as_array().unwrap().iter();
            (
                call[end]["name"].as_str().unwrap().to_owned(),
                call[end]["detail"].as_str().unwrap().to_owned(),
                lines
                    .map(|r| r["start"]["line"].as_u64().unwrap())
                    .collect(),
            )
        })
        .collect()
    };
    let call = |name: &str, detail: &str, lines: &[u64]| {
        (name.to_owned(), detail.to_owned(), lines.to_vec())
    };
    let mut s = Session::default();
    s.open(&top, CALLS_TOP);
    let from_top = s.request("callHierarchy/outgoingCalls", json!({"item": top_item}));
    let from_buf = s.request("callHierarchy/outgoingCalls", json!({"item": buf_item}));
    let to_buf = s.request("callHierarchy/incomingCalls", json!({"item": buf_item}));
    let a = s.run();
    assert_eq!(
        calls(a.result(from_top), "to"),
        [
            call("buf", "×2", &[6, 8]),
            call("inv", "×1", &[7]),
            call("nosuch", "×1, no definition", &[9]),
        ]
    );
    assert_eq!(
        calls(a.result(from_buf), "to"),
        [call("inv", "×2", &[3, 4])]
    );
    assert_eq!(
        calls(a.result(to_buf), "from"),
        [call("top.sp", "×2", &[6, 8])]
    );
    // `inv` is defined in the included file, and both cells call it
    let inv_item = a.result(from_buf)[0]["to"].clone();
    assert_eq!(inv_item["uri"], cells);
    let mut s = Session::default();
    s.open(&top, CALLS_TOP);
    let to_inv = s.request("callHierarchy/incomingCalls", json!({"item": inv_item}));
    let a = s.run();
    assert_eq!(
        calls(a.result(to_inv), "from"),
        [call("buf", "×2", &[3, 4]), call("top.sp", "×1", &[7])]
    );
}

const PINS: &str = "\
* the nodes of X lines
.subckt nand a b y vdd vss
m1 y a n1 vss nch
m2 n1 b vss vss nch
.ends
.model nch nmos level=1
x1 in1 in2
+ out VDD 0 nand
x2 a b y nand
x3 p q nosuch
.end
";

/// Before a node of an `X` line, the name of the port that it connects:
/// the nodes of an `X` line are known by their place only. Not where the
/// node has the name of its port, and not past the ports of the subckt.
#[test]
fn the_nodes_of_an_x_line_show_their_ports() {
    let folder = Folder::new("pins");
    let top = folder.uri("top.sp");
    let mut s = Session::default();
    s.open(&top, PINS);
    let hints = s.request("textDocument/inlayHint", all_lines(&top));
    let a = s.run();
    let pin = |line: u64, column: u64, label: &str| (line, column, label.to_owned());
    assert_eq!(
        pins_of(a.result(hints)),
        [
            pin(6, 3, "a:"),
            pin(6, 7, "b:"),
            pin(7, 2, "y:"),
            pin(7, 10, "vss:"),
        ]
    );
    let first = &a.result(hints)[0];
    assert_eq!(first["kind"], 2);
    assert_eq!(first["paddingRight"], true);

    // the editor can turn them off
    let mut s = Session::default();
    s.request(
        "initialize",
        json!({"initializationOptions": {"pinNames": false}}),
    );
    s.open(&top, PINS);
    let hints = s.request("textDocument/inlayHint", all_lines(&top));
    let a = s.run();
    assert_eq!(pins_of(a.result(hints)), []);
}

const MARKED: &str = "\
* the uses of a name in its document
.param wn=1u half='wn/2'
.subckt inv a y vdd
m1 y a 0 0 nch w=wn
r1 a y 'half*1k'
.ends inv
x1 in out vdd inv
x2 out o2 vdd inv
r9 out 0 1k
.end
";

/// The places of the document that name what the cursor is on: the
/// editor marks them all, the definition as the place that is written.
#[test]
fn the_uses_of_the_name_under_the_cursor_are_marked() {
    let folder = Folder::new("marked");
    let top = folder.uri("top.sp");
    let mut s = Session::default();
    s.open(&top, MARKED);
    let ask = |s: &mut Session, line: u32, character: u32| {
        s.at("textDocument/documentHighlight", &top, line, character)
    };
    let parameter = ask(&mut s, 3, 17);
    let subckt = ask(&mut s, 6, 15);
    let net = ask(&mut s, 8, 4);
    let port = ask(&mut s, 4, 3);
    let nothing = ask(&mut s, 0, 3);
    let a = s.run();
    // each mark as (line, column, kind: 3 where the name is defined)
    let marks = |id: u64| -> Vec<(u64, u64, u64)> {
        let mut marks: Vec<(u64, u64, u64)> = a
            .result(id)
            .as_array()
            .expect("marks")
            .iter()
            .map(|m| {
                let start = &m["range"]["start"];
                (
                    start["line"].as_u64().unwrap(),
                    start["character"].as_u64().unwrap(),
                    m["kind"].as_u64().unwrap(),
                )
            })
            .collect();
        marks.sort();
        marks
    };
    // `wn`: its `.param`, its use in the same statement and in the subckt
    assert_eq!(marks(parameter), [(1, 7, 3), (1, 19, 2), (3, 17, 2)]);
    // `inv`: the `.subckt` line and the two X lines
    assert_eq!(marks(subckt), [(2, 8, 3), (6, 14, 2), (7, 14, 2)]);
    // the net `out` of the top level: three places
    assert_eq!(marks(net), [(6, 6, 2), (7, 3, 2), (8, 3, 2)]);
    // the port `a` in its subckt: the header and two nodes
    assert_eq!(marks(port), [(2, 12, 3), (3, 5, 2), (4, 3, 2)]);
    assert_eq!(a.result(nothing), &Value::Null);
}

/// The uses of a subckt with many `X` lines come in a time that grows
/// with their number, not with its square: each place is given once, and
/// is looked up by its text, not compared with every place before it.
#[test]
fn many_uses_of_a_name_are_listed_in_time() {
    let folder = Folder::new("many_uses");
    let top = folder.uri("top.sp");
    let lines = 30_000;
    let mut text = String::from("* many uses\n.subckt cell a b\nr1 a b 1k\n.ends\n");
    for n in 0..lines {
        writeln!(text, "x{n} n{n} out cell").unwrap();
    }
    text.push_str(".end\n");
    let mut s = Session::default();
    s.open(&top, &text);
    let uses = s.at("textDocument/references", &top, 1, 9);
    let started = std::time::Instant::now();
    let a = s.run();
    // the definition, and each X line
    assert_eq!(a.result(uses).as_array().unwrap().len(), lines + 1);
    // (30000 places took 66 s when each was compared with all before it)
    assert!(started.elapsed() < std::time::Duration::from_secs(20));
}

const NETS: &str = "\
* nets through cells
.global vcc
.subckt nand2 a b y vdd vss
mp1 y a vdd vdd pch
mn1 y a n1 vss nch
mn2 n1 b vss vss nch
r9 vcc y 1k
.ends nand2
.subckt latch s r q qb vdd vss
x1 s qb q vdd vss nand2
x2 r q qb vdd vss nand2
.ends latch
.model nch nmos level=1
.model pch pmos level=1
xl set rst out outb vdd 0 latch
xg out en gated vdd 0 nand2
c1 out 0 1f
r1 vcc out 1k
.end
";

/// A net goes on below its cell, in each subckt that an `X` line gives it
/// to as a port: its uses are the places of all of them. A name of
/// `.global` is one net in every cell. The tree of a net steps through
/// one `X` line at a time, down and up.
#[test]
fn a_net_is_followed_through_the_cells() {
    let folder = Folder::new("nets");
    let top = folder.uri("top.sp");
    let mut s = Session::default();
    s.open(&top, NETS);
    let uses = |s: &mut Session, line: u32, character: u32| {
        s.request(
            "textDocument/references",
            json!({"textDocument": {"uri": top},
                "position": {"line": line, "character": character},
                "context": {"includeDeclaration": false}}),
        )
    };
    let out = uses(&mut s, 16, 3);
    let vcc = uses(&mut s, 17, 3);
    let root = s.at("textDocument/prepareTypeHierarchy", &top, 16, 3);
    let a = s.run();
    let places = |id: u64| -> Vec<(u64, u64)> {
        let mut places: Vec<(u64, u64)> = a
            .result(id)
            .as_array()
            .unwrap()
            .iter()
            .map(|l| {
                let start = &l["range"]["start"];
                (
                    start["line"].as_u64().unwrap(),
                    start["character"].as_u64().unwrap(),
                )
            })
            .collect();
        places.sort();
        places
    };
    // `out` of the top level; `q` of `latch` (by `xl`), then `y` and `b`
    // of `nand2` (by `x1` and `x2`); `a` of `nand2` (by `xg`)
    assert_eq!(
        places(out),
        [
            (3, 4),
            (3, 6),
            (4, 4),
            (4, 6),
            (5, 7),
            (6, 7),
            (9, 8),
            (10, 5),
            (14, 11),
            (15, 3),
            (16, 3),
            (17, 7),
        ]
    );
    // the `.global` line, the subckt with no port of the name, the top
    assert_eq!(places(vcc), [(1, 8), (6, 3), (17, 3)]);
    let out_item = a.result(root)[0].clone();
    assert_eq!(out_item["name"], "out");
    assert_eq!(out_item["detail"], "top level of top.sp");

    // each step as (name, detail, line, column)
    let steps = |answer: &Value| -> Vec<(String, String, u64, u64)> {
        let list = answer.as_array().unwrap().iter();
        list.map(|item| {
            let start = &item["selectionRange"]["start"];
            (
                item["name"].as_str().unwrap().to_owned(),
                item["detail"].as_str().unwrap().to_owned(),
                start["line"].as_u64().unwrap(),
                start["character"].as_u64().unwrap(),
            )
        })
        .collect()
    };
    let step = |name: &str, detail: &str, line: u64, column: u64| {
        (name.to_owned(), detail.to_owned(), line, column)
    };
    let ask = |method: &str, item: &Value| -> Value {
        let mut s = Session::default();
        s.open(&top, NETS);
        let id = s.request(method, json!({"item": item}));
        s.run().result(id).clone()
    };
    let below_out = ask("typeHierarchy/subtypes", &out_item);
    assert_eq!(
        steps(&below_out),
        [
            step("q", "xl: port of latch", 8, 18),
            step("a", "xg: port of nand2", 2, 14),
        ]
    );
    let below_q = ask("typeHierarchy/subtypes", &below_out[0]);
    assert_eq!(
        steps(&below_q),
        [
            step("y", "x1: port of nand2", 2, 18),
            step("b", "x2: port of nand2", 2, 16),
        ]
    );
    // up from `y` of `nand2`: the net of each X line that calls it
    assert_eq!(
        steps(&ask("typeHierarchy/supertypes", &below_q[0])),
        [
            step("q", "x1 in latch", 9, 8),
            step("qb", "x2 in latch", 10, 7),
            step("gated", "xg in top.sp", 15, 10),
        ]
    );
    // nothing is above a net of the top level
    assert_eq!(ask("typeHierarchy/supertypes", &out_item), json!([]));
}
