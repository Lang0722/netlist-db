// cargo run --release -p netlist-query --example ask -- DECK [--top NAME] [--explore] < QUESTIONS
//
// Answers questions about the deck DECK, one question a line on stdin, one
// answer a line on stdout, as JSON: the answer of the query, or
// `{"error": {"kind", "message", "suggestions"}}` when it fails (the form
// that the Python binding gives). `--top NAME` loads the deck with the
// definition NAME as the root of the instance paths (`LoadOptions::top`).
//
// A question is the name of a query and its arguments, with a tab between
// them. An empty argument is "none" (no filter, no cursor, every level):
//
//     load
//     summary
//     diagnostics     LEVEL  LIMIT  CURSOR
//     list_subckts    FILTER  SORT  LIMIT  CURSOR
//     subckt_info     NAME  LIMIT  CURSOR
//     subckt_text     NAME  LIMIT  CURSOR
//     instances_of    NAME  LIMIT  CURSOR
//     element_info    PATH
//     resolve_param   SCOPE_PATH  NAME
//     resolve_element PATH
//     resolve_model   PATH  NAME,NAME...  LIMIT  CURSOR
//     net_info        SCOPE_PATH  NET  VIEW  LIMIT  CURSOR
//     trace_net       SCOPE_PATH  NET  DIRECTION  DEPTH  LIMIT  CURSOR
//
// `load` answers `{"ok": true}`, or the error of the load; after a load
// that failed, every question gets that error.
//
// With `--explore` it reads no questions: it prints the questions to ask
// about this deck, found by asking (every subckt, the elements and nets of
// the scopes from the top down, the parameters, some pages and some names
// that do not exist). `cpp/tests/answers.py` gives them to this tool and to
// `spice_query`, the C++ engine, and compares the answers.
use netlist_query::{LoadOptions, Netlist, Page, QueryError};
use serde_json::{Value, json};
use std::{
    collections::HashSet,
    io::{BufRead, Write},
    process::exit,
};

/// A limit that gives every item of a list in one page.
const ALL: &str = "1000000";

fn main() {
    let usage = || -> ! {
        eprintln!("usage: ask DECK [--top NAME] [--explore] < QUESTIONS");
        exit(2)
    };
    let mut args = std::env::args().skip(1);
    let deck = args.next().unwrap_or_else(|| usage());
    let mut options = LoadOptions::new(&deck);
    let mut explore = false;
    while let Some(flag) = args.next() {
        match flag.as_str() {
            "--explore" => explore = true,
            "--top" => options.top = Some(args.next().unwrap_or_else(|| usage())),
            _ => usage(),
        }
    }
    let loaded = Netlist::load(&options);
    let stdout = std::io::stdout();
    let mut out = std::io::BufWriter::new(stdout.lock());
    if explore {
        let text = std::fs::read(&deck).unwrap_or_default();
        let top = options.top.as_deref();
        let questions = explore_deck(&loaded, &String::from_utf8_lossy(&text), top);
        for question in questions {
            writeln!(out, "{question}").expect("stdout");
        }
        return;
    }
    for line in std::io::stdin().lock().lines() {
        let line = line.expect("stdin");
        writeln!(out, "{}", answer(&loaded, &line)).expect("stdout");
    }
}

// ------------------------------------------------------------- the answers

type Loaded = Result<Netlist, netlist_query::LoadError>;

/// The answer to `question` as JSON.
fn answer(loaded: &Loaded, question: &str) -> Value {
    let net = match loaded {
        Ok(net) => net,
        Err(e) => {
            let kind = match e {
                netlist_query::LoadError::Io(_) => "io",
                netlist_query::LoadError::NoTopLevel(_) => "no_top_level",
            };
            return json!({"error": {"kind": kind, "message": e.to_string(), "suggestions": []}});
        }
    };
    let fields: Vec<&str> = question.split('\t').collect();
    match ask(net, &fields) {
        Ok(value) => value,
        Err(e) => error_json(&e),
    }
}

/// The error `e` in the form of the Python binding.
fn error_json(e: &QueryError) -> Value {
    let message = e.to_string();
    let kind = match e {
        QueryError::NotFound {
            what,
            name,
            suggestions,
        } => {
            return json!({"error": {
                "kind": "not_found", "message": message, "suggestions": suggestions,
                "what": what, "name": name,
            }});
        }
        QueryError::BadArgument(_) => "bad_argument",
        QueryError::SourceChanged(_) => "source_changed",
        QueryError::SourceUnreadable(_) => "source_unreadable",
        QueryError::OverLimit(_) => "over_limit",
    };
    json!({"error": {"kind": kind, "message": message, "suggestions": []}})
}

fn bad(message: String) -> QueryError {
    QueryError::BadArgument(message)
}

/// `text` as an argument that can be left out.
fn optional(text: &str) -> Option<&str> {
    (!text.is_empty()).then_some(text)
}

/// The page that the fields `limit` and `cursor` ask for.
fn page(limit: &str, cursor: &str) -> Result<Page, QueryError> {
    Ok(Page {
        limit: limit
            .parse()
            .map_err(|_| bad(format!("limit `{limit}` is not a number")))?,
        cursor: optional(cursor).map(str::to_owned),
    })
}

fn to_json(answer: impl serde::Serialize) -> Result<Value, QueryError> {
    Ok(serde_json::to_value(answer).expect("an answer is JSON"))
}

/// Runs the query that `fields` names.
fn ask(net: &Netlist, fields: &[&str]) -> Result<Value, QueryError> {
    match *fields {
        ["load"] => Ok(json!({"ok": true})),
        ["summary"] => to_json(net.summary()),
        ["diagnostics", level, limit, cursor] => {
            let level = optional(level).map(str::parse).transpose()?;
            to_json(net.diagnostics(level, &page(limit, cursor)?)?)
        }
        ["list_subckts", filter, sort, limit, cursor] => {
            to_json(net.list_subckts(optional(filter), sort.parse()?, &page(limit, cursor)?)?)
        }
        ["subckt_info", name, limit, cursor] => {
            to_json(net.subckt_info(name, &page(limit, cursor)?)?)
        }
        ["subckt_text", name, limit, cursor] => {
            to_json(net.subckt_text(name, &page(limit, cursor)?)?)
        }
        ["instances_of", name, limit, cursor] => {
            to_json(net.instances_of(name, &page(limit, cursor)?)?)
        }
        ["element_info", path] => to_json(net.element_info(path)?),
        ["resolve_param", scope, name] => to_json(net.resolve_param(scope, name)?),
        ["resolve_element", path] => to_json(net.resolve_element(path)?),
        ["resolve_model", path, names, limit, cursor] => {
            let names: Vec<&str> = names.split(',').filter(|n| !n.is_empty()).collect();
            to_json(net.resolve_model(path, &names, &page(limit, cursor)?)?)
        }
        ["net_info", scope, name, view, limit, cursor] => {
            to_json(net.net_info(scope, name, view.parse()?, &page(limit, cursor)?)?)
        }
        ["trace_net", scope, name, direction, depth, limit, cursor] => {
            let depth = depth
                .parse()
                .map_err(|_| bad(format!("depth `{depth}` is not a number")))?;
            to_json(net.trace_net(
                scope,
                name,
                direction.parse()?,
                depth,
                &page(limit, cursor)?,
            )?)
        }
        _ => Err(bad(format!("`{}` is not a question", fields.join(" ")))),
    }
}

// ----------------------------------------------------------- the questions

/// How much of a deck the exploration asks about: a large deck gets these
/// many questions of each kind, not one for each of its lines.
const MAX_SUBCKTS: usize = 60;
const MAX_SCOPES: usize = 40;
const MAX_DEPTH: usize = 4;
const MAX_ELEMENTS: usize = 40;
const MAX_NETS: usize = 30;
const MAX_NAMES: usize = 60;

/// The questions of one deck, in the order they are asked, each once.
struct Explorer<'a> {
    loaded: &'a Loaded,
    questions: Vec<String>,
    asked: HashSet<String>,
}

impl Explorer<'_> {
    /// Asks the question `fields` and gives its answer.
    fn ask(&mut self, fields: &[&str]) -> Value {
        let question = fields.join("\t");
        if self.asked.insert(question.clone()) {
            self.questions.push(question.clone());
        }
        answer(self.loaded, &question)
    }

    /// Asks a query with a page: all its items, then its first two items
    /// and the page after them. `fields` ends before the limit. Gives the
    /// answer with all the items.
    fn ask_paged(&mut self, fields: &[&str]) -> Value {
        let with = |limit: &'static str, cursor: &'static str| {
            let mut all: Vec<&str> = fields.to_vec();
            all.extend([limit, cursor]);
            all
        };
        let whole = self.ask(&with(ALL, ""));
        self.ask(&with("2", ""));
        self.ask(&with("2", "2"));
        whole
    }
}

/// The texts of the list `key` of `value`, each the field `field` of an
/// item (or the item itself when `field` is empty).
fn texts(value: &Value, key: &str, field: &str) -> Vec<String> {
    let items = value[key]
        .as_array()
        .or_else(|| value[key]["items"].as_array());
    items
        .into_iter()
        .flatten()
        .filter_map(|item| match field {
            "" => item.as_str(),
            _ => item[field].as_str(),
        })
        .map(str::to_owned)
        .collect()
}

/// `items` without repeats, at most `max` of them, in their order.
fn first_distinct(items: impl IntoIterator<Item = String>, max: usize) -> Vec<String> {
    let mut seen = HashSet::new();
    items
        .into_iter()
        .filter(|item| seen.insert(item.to_ascii_lowercase()))
        .take(max)
        .collect()
}

/// The first word of each line of `text`: the names of its element lines
/// are among them.
fn first_words(text: &str) -> Vec<String> {
    let words = text
        .lines()
        .filter_map(|line| line.split_whitespace().next())
        .filter(|word| word.starts_with(|c: char| c.is_ascii_alphabetic()))
        .map(str::to_owned);
    first_distinct(words, MAX_ELEMENTS)
}

/// The words of `text` that stand before a `=`: the names of its
/// parameters are among them.
fn assigned_names(text: &str) -> Vec<String> {
    let is_name = |c: char| c.is_ascii_alphanumeric() || c == '_';
    let names = text.match_indices('=').filter_map(|(at, _)| {
        let before = text[..at].trim_end();
        let start = before.rfind(|c| !is_name(c)).map_or(0, |p| p + 1);
        (start < before.len()).then(|| before[start..].to_owned())
    });
    first_distinct(names, MAX_NAMES)
}

/// A scope to explore: an instance path, and the subckt of that instance
/// (none for the top level). The first scope is the root: the top level,
/// or the definition `top` of the load.
struct Scope {
    path: String,
    subckt: Option<String>,
    depth: usize,
}

fn explore_deck(loaded: &Loaded, top_text: &str, top: Option<&str>) -> Vec<String> {
    let mut e = Explorer {
        loaded,
        questions: Vec::new(),
        asked: HashSet::new(),
    };
    e.ask(&["load"]);
    e.ask(&["summary"]);
    for level in ["", "error", "warning", "info"] {
        e.ask_paged(&["diagnostics", level]);
    }
    e.ask(&["diagnostics", "", "2", "x"]);

    // the subckts
    let rows = e.ask_paged(&["list_subckts", "", "name"]);
    e.ask_paged(&["list_subckts", "", "copies"]);
    e.ask_paged(&["list_subckts", "", "devices"]);
    let subckts = first_distinct(texts(&rows, "items", "name"), MAX_SUBCKTS);
    if let Some(first) = subckts.first() {
        let start: String = first.chars().take(2).collect();
        e.ask(&["list_subckts", &start, "name", ALL, ""]);
        e.ask(&["list_subckts", &format!("{start}*"), "name", ALL, ""]);
        e.ask(&["subckt_info", &format!("{first}_no"), ALL, ""]);
    }
    for name in &subckts {
        e.ask_paged(&["subckt_info", name]);
        e.ask_paged(&["subckt_text", name]);
        e.ask_paged(&["instances_of", name]);
    }

    // the scopes, from the top down
    let names = assigned_names(top_text);
    let mut scopes = vec![Scope {
        path: String::new(),
        subckt: top.map(str::to_owned),
        depth: 0,
    }];
    let mut next = 0;
    while next < scopes.len() && next < MAX_SCOPES {
        let Scope {
            path,
            subckt,
            depth,
        } = &scopes[next];
        let (path, subckt, depth) = (path.clone(), subckt.clone(), *depth);
        next += 1;

        let mut params = names.clone();
        let elements = match &subckt {
            None => first_words(top_text),
            Some(name) => {
                let info = e.ask(&["subckt_info", name, ALL, ""]);
                params.extend(texts(&info, "params", "name"));
                params.extend(texts(&info, "defaults", "name"));
                first_distinct(texts(&info, "elements", "name"), MAX_ELEMENTS)
            }
        };
        let mut nets = Vec::new();
        for element in &elements {
            let element_path = match path.as_str() {
                "" => element.clone(),
                _ => format!("{path}.{element}"),
            };
            let info = e.ask(&["element_info", &element_path]);
            e.ask(&["resolve_element", &element_path]);
            e.ask_paged(&["resolve_model", &element_path, ""]);
            nets.extend(texts(&info, "pins", "net"));
            if let Some(child) = info["binds_to"].as_str()
                && depth < MAX_DEPTH
            {
                scopes.push(Scope {
                    path: element_path,
                    subckt: Some(child.to_owned()),
                    depth: depth + 1,
                });
            }
        }
        for name in first_distinct(params, MAX_NAMES) {
            e.ask(&["resolve_param", &path, &name]);
        }
        for net in first_distinct(nets, MAX_NETS) {
            e.ask_paged(&["net_info", &path, &net, "logical"]);
            e.ask_paged(&["net_info", &path, &net, "physical"]);
            for direction in ["down", "up", "both"] {
                e.ask_paged(&["trace_net", &path, &net, direction, "3"]);
            }
        }
    }

    // what does not exist
    e.ask(&["element_info", ""]);
    e.ask(&["element_info", "no_such_element"]);
    e.ask(&["resolve_param", "no_such_scope", "x"]);
    e.ask(&["resolve_param", "", "no_such_name"]);
    e.ask(&["net_info", "", "no_such_net", "logical", ALL, ""]);
    e.ask(&["trace_net", "", "no_such_net", "down", "3", ALL, ""]);
    e.questions
}
