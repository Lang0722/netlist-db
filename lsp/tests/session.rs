//! Sessions of the server on small decks: the messages of an editor go in,
//! and the answers are read as the protocol writes them.
use netlist_lsp::{
    rpc::{read_message, write_message},
    server::Server,
    uri,
};
use serde_json::{Value, json};
use std::{
    fs,
    io::Cursor,
    path::{Path, PathBuf},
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
            .run(&mut Cursor::new(self.input), &mut output)
            .unwrap();
        let mut input = Cursor::new(output);
        let mut messages = Vec::new();
        while let Some(message) = read_message(&mut input).unwrap() {
            messages.push(message);
        }
        Answers(messages)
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
        asked.push(s.request("textDocument/foldingRange", document.clone()));
        s.send(json!({"jsonrpc": "2.0", "method": "textDocument/didClose", "params": document}));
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
