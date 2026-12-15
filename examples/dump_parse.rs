// cargo run --release --example dump_parse -- [options] deck.sp [more files...]
//
// Prints the parse of a netlist, one record a line, in the netlist order of
// each level. This is the reference for the C++ front end in `cpp/`: its
// tool `spice_dump` prints the same lines for the same files, and
// `cpp/tests/parity.py` compares the two.
//
// Options:
//   --title notdot|auto|yes|no   how line 1 of a top file is read (default notdot)
//   --skip-prot                  do not read the text of `.prot` regions
//   --lib-override FILE:FROM:TO  load the section TO where `.lib FILE FROM` is called
//
// The format (the C++ tool has the same description in `cpp/tools/dump.h`):
//   a text of the file is  <line>:<start>:"<text>"
//   a number is            #<the 16 hex digits of its bits>
//   an expression is       '<text of the file>'
use netlist_db::{
    FileId, LibOverride, ParseError, ParseErrorInner, ParseOptions, ParsedId, Pos, Span, TitleLine,
    ast::{
        DataFilesBuilder, DataValuesBuilder, KeyValueBuilder, ModelTypeBuilder, TokenBuilder,
        UnknownBuilder, ValueBuilder,
    },
    instance::{InstanceBuilder, InstanceCtxBuilder, SourceBuilder},
    parse_tree::{ASTBuilder, CondLine, LocalAST, Segment, SubcktBuilder},
    parser::parse_top_multi_with,
};
use std::{collections::HashSet, env, fmt::Write as _, path::PathBuf, process::exit};

/// The printer of one file: its text, and the lines written so far
struct Dump<'a> {
    text: &'a str,
    /// The name of each file of the parse, as a file header prints it
    names: &'a [String],
    out: &'a mut String,
}

/// `s` with the characters that would break a line or a quoted text escaped
fn escape(s: &str) -> String {
    let mut out = String::with_capacity(s.len());
    for c in s.chars() {
        match c {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c => out.push(c),
        }
    }
    out
}

fn kind_name(e: &ParseErrorInner) -> String {
    let debug = format!("{e:?}");
    let end = debug
        .find(|c: char| !c.is_alphanumeric())
        .unwrap_or(debug.len());
    match &debug[..end] {
        "Nom" => "Syntax".to_owned(),
        name => name.to_owned(),
    }
}

impl Dump<'_> {
    fn span(&self, s: Span) -> String {
        format!(
            "{}:{}:\"{}\"",
            s.line_num,
            s.start,
            escape(&self.text[s.start..s.end()])
        )
    }

    fn value(&self, v: &ValueBuilder) -> String {
        match v {
            ValueBuilder::Num(n) => format!("#{:016x}", n.to_bits()),
            ValueBuilder::Expr(s) => format!("'{}'", self.span(*s)),
        }
    }

    fn kv(&self, kv: &KeyValueBuilder) -> String {
        format!("{}={}", self.span(kv.k), self.value(&kv.v))
    }

    fn kvs(&self, params: &[KeyValueBuilder]) -> String {
        let items: Vec<String> = params.iter().map(|kv| self.kv(kv)).collect();
        format!("[{}]", items.join(" "))
    }

    fn spans(&self, spans: &[Span]) -> String {
        let items: Vec<String> = spans.iter().map(|s| self.span(*s)).collect();
        format!("({})", items.join(" "))
    }

    fn opt_span(&self, s: Option<Span>) -> String {
        s.map_or_else(|| "-".to_owned(), |s| self.span(s))
    }

    fn opt_value(&self, v: Option<&ValueBuilder>) -> String {
        v.map_or_else(|| "-".to_owned(), |v| self.value(v))
    }

    fn positional(&self, values: &[(Span, ValueBuilder)]) -> String {
        let items: Vec<String> = values
            .iter()
            .map(|(s, v)| format!("{}:{}", self.span(*s), self.value(v)))
            .collect();
        format!("<{}>", items.join(" "))
    }

    fn opt_spanned(&self, v: Option<&(Span, ValueBuilder)>) -> String {
        v.map_or_else(
            || "-".to_owned(),
            |(s, v)| format!("{}:{}", self.span(*s), self.value(v)),
        )
    }

    fn pos(p: Option<Pos>) -> String {
        p.map_or_else(|| "-".to_owned(), |p| format!("{}:{}", p.line_num, p.start))
    }

    fn line(&mut self, depth: usize, text: &str) {
        for _ in 0..depth {
            self.out.push_str("  ");
        }
        self.out.push_str(text);
        self.out.push('\n');
    }

    fn source(&self, s: &SourceBuilder) -> String {
        let func = s.func.as_ref().map_or_else(
            || "-".to_owned(),
            |f| format!("{}{{{}}}", self.span(f.name), self.span(f.args)),
        );
        format!(
            "dc={} ac={} phase={} func={} params={}",
            self.opt_spanned(s.dc.as_ref()),
            self.opt_spanned(s.ac_mag.as_ref()),
            self.opt_spanned(s.ac_phase.as_ref()),
            func,
            self.kvs(&s.params)
        )
    }

    fn element(&self, inst: &InstanceBuilder) -> String {
        use InstanceCtxBuilder as C;
        let name = self.span(inst.name);
        let rcl = |letter: &str, r: &netlist_db::instance::RclBuilder| {
            format!(
                "elem {letter} {name} nodes={} model={} value={} pos={} params={}",
                self.spans(&[r.n1, r.n2]),
                self.opt_span(r.model),
                self.opt_value(r.value.as_ref()),
                self.positional(&r.positional),
                self.kvs(&r.params)
            )
        };
        match &inst.ctx {
            C::Resistor(r) => rcl("R", r),
            C::Capacitor(r) => rcl("C", r),
            C::Inductor(r) => rcl("L", r),
            C::Voltage(v) => format!(
                "elem V {name} nodes={} {}",
                self.spans(&[v.n1, v.n2]),
                self.source(&v.source)
            ),
            C::Current(c) => format!(
                "elem I {name} nodes={} {}",
                self.spans(&[c.n1, c.n2]),
                self.source(&c.source)
            ),
            C::MOSFET(m) => {
                let mut nodes = vec![m.nd, m.ng, m.ns];
                nodes.extend(m.nb);
                format!(
                    "elem M {name} nodes={} extra={} model={} pos={} params={}",
                    self.spans(&nodes),
                    self.spans(&m.extra_nodes),
                    self.span(m.mname),
                    self.positional(&m.positional),
                    self.kvs(&m.params)
                )
            }
            C::BJT(b) => {
                let mut nodes = vec![b.nc, b.nb, b.ne];
                nodes.extend(b.ns);
                format!(
                    "elem Q {name} nodes={} model={} pos={} params={}",
                    self.spans(&nodes),
                    self.span(b.mname),
                    self.positional(&b.positional),
                    self.kvs(&b.params)
                )
            }
            C::Diode(d) => format!(
                "elem D {name} nodes={} model={} pos={} params={}",
                self.spans(&[d.nplus, d.nminus]),
                self.span(d.mname),
                self.positional(&d.positional),
                self.kvs(&d.params)
            ),
            C::Subckt(x) => format!(
                "elem X {name} nodes={} subckt={} params={}",
                self.spans(&x.nodes),
                self.span(x.cktname),
                self.kvs(&x.params)
            ),
            C::ControlledSource(e) => {
                let ctrl: Vec<String> = e
                    .ctrl_nodes
                    .iter()
                    .map(|(p, n)| format!("{},{}", self.span(*p), self.span(*n)))
                    .collect();
                let coeffs: Vec<String> = e.coeffs.iter().map(|v| self.value(v)).collect();
                let pwl = e.pwl.as_ref().map_or_else(
                    || "-".to_owned(),
                    |p| {
                        let points: Vec<String> = p
                            .points
                            .iter()
                            .map(|(x, y)| format!("{},{}", self.value(x), self.value(y)))
                            .collect();
                        format!(
                            "{}/{}/<{}>",
                            self.span(p.function),
                            p.ndim,
                            points.join(" ")
                        )
                    },
                );
                format!(
                    "elem {:?} {name} nodes={} keyword={} poly={} pwl={} ctrl=<{}> sources={} coeffs=<{}> params={}",
                    e.kind,
                    self.spans(&[e.n1, e.n2]),
                    self.opt_span(e.keyword),
                    e.poly.map_or_else(|| "-".to_owned(), |n| n.to_string()),
                    pwl,
                    ctrl.join(" "),
                    self.spans(&e.ctrl_sources),
                    coeffs.join(" "),
                    self.kvs(&e.params)
                )
            }
            C::MutualInductor(k) => format!(
                "elem K {name} inductors={} coupling={} params={}",
                self.spans(&[k.l1, k.l2]),
                self.value(&k.coupling),
                self.kvs(&k.params)
            ),
            C::Unknown {
                r#type,
                nodes,
                params,
            } => format!(
                "elem ?{} {name} nodes={} params={}",
                char::from(*r#type).to_ascii_lowercase(),
                self.spans(nodes),
                self.kvs(params)
            ),
        }
    }

    fn model_type(&self, t: &ModelTypeBuilder) -> String {
        match t {
            ModelTypeBuilder::Unknown(s) => format!("?{}", self.span(*s)),
            known => format!("{known:?}"),
        }
    }

    fn data_files(&self, kind: &str, f: &DataFilesBuilder) -> String {
        let files: Vec<String> = f
            .files
            .iter()
            .map(|file| {
                let cols: Vec<String> = file
                    .pname_col_num
                    .iter()
                    .map(|p| format!("{}={}", self.span(p.pname), p.col_num))
                    .collect();
                format!("{}[{}]", self.span(file.file), cols.join(" "))
            })
            .collect();
        format!(
            "{kind} files=<{}> out={}",
            files.join(" "),
            self.opt_span(f.out)
        )
    }

    fn unknown(&self, u: &UnknownBuilder) -> String {
        let tokens: Vec<String> = u
            .tokens
            .iter()
            .map(|t| match t {
                TokenBuilder::KV(kv) => format!("kv({})", self.kv(kv)),
                TokenBuilder::Value(v) => format!("val({})", self.value(v)),
                TokenBuilder::V(s) => format!("V({})", self.span(*s)),
                TokenBuilder::I(s) => format!("I({})", self.span(*s)),
            })
            .collect();
        format!(
            "cmd={} raw={} tokens=<{}>",
            self.span(u.cmd),
            self.span(u.raw),
            tokens.join(" ")
        )
    }

    fn diag(&self, e: &ParseError) -> String {
        let msg = match &e.err {
            ParseErrorInner::Unknown(cmd) => {
                format!(
                    "Unknown command `{}`, kept as-is",
                    &self.text[cmd.start..cmd.end()]
                )
            }
            ParseErrorInner::IO(_) => "the file cannot be read".to_owned(),
            other => other.to_string(),
        };
        // (the error of an unknown command holds its word itself)
        let word = match &e.err {
            ParseErrorInner::Unknown(cmd) => Some(*cmd),
            _ => e.at,
        };
        let at = word.map_or_else(
            || "-".to_owned(),
            |s| format!("{}:{}+{}", s.line_num, s.start, s.len),
        );
        format!(
            "diag {} {} pos={} at={} \"{}\"",
            kind_name(&e.err),
            if e.is_warning() { "warning" } else { "error" },
            Self::pos(e.pos),
            at,
            escape(&msg)
        )
    }

    /// The records of `local`, each with the line and the offset where it
    /// starts: the key of the netlist order
    fn local(&mut self, depth: usize, local: &LocalAST, files: &mut Vec<ParsedId>) {
        // (key, the lines of the record)
        let mut records: Vec<((u32, usize), Vec<String>)> = Vec::new();
        let key = |s: Span| (s.line_num.get(), s.start);
        let mut one = |s: Span, line: String| records.push((key(s), vec![line]));
        for i in &local.instance {
            one(i.name, self.element(i));
        }
        for m in &local.model {
            one(
                m.name,
                format!(
                    "model {} type={} params={}",
                    self.span(m.name),
                    self.model_type(&m.model_type),
                    self.kvs(&m.params)
                ),
            );
        }
        for kv in &local.param {
            one(kv.k, format!("param {}", self.kv(kv)));
        }
        for f in &local.param_func {
            one(
                f.name,
                format!(
                    "func {} args={} body={}",
                    self.span(f.name),
                    self.spans(&f.args),
                    self.span(f.body)
                ),
            );
        }
        for g in &local.global {
            one(*g, format!("global {}", self.span(*g)));
        }
        for c in &local.connect {
            one(
                c.node1,
                format!("connect {} {}", self.span(c.node1), self.span(c.node2)),
            );
        }
        for (k, v) in &local.option {
            one(
                *k,
                format!("option {}={}", self.span(*k), self.opt_value(v.as_ref())),
            );
        }
        for d in &local.data {
            let values = match &d.values {
                DataValuesBuilder::InlineExpr { params, values } => {
                    let v: Vec<String> = values.iter().map(|v| self.value(v)).collect();
                    format!(
                        "expr params={} values=<{}>",
                        self.spans(params),
                        v.join(" ")
                    )
                }
                DataValuesBuilder::InlineNum { params, values } => {
                    let v: Vec<String> = values
                        .iter()
                        .map(|v| format!("#{:016x}", v.to_bits()))
                        .collect();
                    format!("num params={} values=<{}>", self.spans(params), v.join(" "))
                }
                DataValuesBuilder::MER(f) => self.data_files("mer", f),
                DataValuesBuilder::LAM(f) => self.data_files("lam", f),
            };
            one(d.name, format!("data {} {values}", self.span(d.name)));
        }
        for (what, list) in [("ic", &local.init_condition), ("nodeset", &local.nodeset)] {
            for (node, v, subckt) in list {
                one(
                    *node,
                    format!(
                        "{what} {} {} subckt={}",
                        self.span(*node),
                        self.value(v),
                        self.opt_span(*subckt)
                    ),
                );
            }
        }
        for u in &local.unknown {
            one(u.cmd, format!("command {}", self.unknown(u)));
        }
        for (first, last) in &local.protected {
            records.push(((*first, 0), vec![format!("protected {first} {last}")]));
        }
        for line in &local.ignored_end {
            records.push(((*line, 0), vec![format!("ignored-end {line}")]));
        }
        for s in &local.subckt {
            let mut inner = String::new();
            let mut sub = Dump {
                text: self.text,
                names: self.names,
                out: &mut inner,
            };
            sub.subckt(depth, s, files);
            records.push((key(s.text), vec![inner]));
        }
        records.sort_by_key(|(key, _)| *key);
        if let Some(title) = local.title {
            let line = format!("title {}", self.span(title));
            self.line(depth, &line);
        }
        for (_, lines) in records {
            for l in lines {
                if l.ends_with('\n') {
                    // (a subckt: its lines are indented already)
                    self.out.push_str(&l);
                } else {
                    self.line(depth, &l);
                }
            }
        }
    }

    fn subckt(&mut self, depth: usize, s: &SubcktBuilder, files: &mut Vec<ParsedId>) {
        let head = format!(
            "subckt {} ports={} params={} text={}:{}+{}",
            self.span(s.name),
            self.spans(&s.ports),
            self.kvs(&s.params),
            s.text.line_num,
            s.text.start,
            s.text.len
        );
        self.line(depth, &head);
        self.level(depth + 1, &s.ast, files);
        self.line(depth, "ends");
    }

    /// The records of a level, then its diagnostics
    fn level(&mut self, depth: usize, ast: &ASTBuilder, files: &mut Vec<ParsedId>) {
        let mut diags: Vec<String> = Vec::new();
        for segment in &ast.segments {
            match segment {
                Segment::Local(local) => {
                    self.local(depth, local, files);
                    diags.extend(local.errors.iter().map(|e| self.diag(e)));
                }
                Segment::Cond { line, pos } => {
                    let text = match line {
                        CondLine::If(c) => format!("cond if {}", self.span(*c)),
                        CondLine::ElseIf(c) => format!("cond elseif {}", self.span(*c)),
                        CondLine::Else => "cond else".to_owned(),
                        CondLine::EndIf => "cond endif".to_owned(),
                    };
                    let text = format!("{text} pos={}", Self::pos(*pos));
                    self.line(depth, &text);
                }
                Segment::Include { res, pos } => {
                    let target = match res.get() {
                        Some(Ok(id)) => {
                            files.push(*id);
                            format!("file {}", self.names[id.0])
                        }
                        Some(Err(e)) => format!("failed {}", self.diag(e)),
                        None => "unresolved".to_owned(),
                    };
                    let text = format!("include pos={} -> {target}", Self::pos(*pos));
                    self.line(depth, &text);
                }
                Segment::Alter { index, pos, stmt } => {
                    let text = format!(
                        "alter {index} pos={} {}",
                        Self::pos(*pos),
                        self.unknown(stmt)
                    );
                    self.line(depth, &text);
                }
            }
        }
        for d in diags {
            self.line(depth, &d);
        }
    }
}

fn file_name(id: &FileId) -> String {
    match id {
        FileId::Include { path } => format!("\"{}\"", escape(&path.display().to_string())),
        FileId::Section { path, section } => format!(
            "\"{}\" section \"{}\"",
            escape(&path.display().to_string()),
            escape(section)
        ),
    }
}

fn usage() -> ! {
    eprintln!(
        "usage: dump_parse [--title notdot|auto|yes|no] [--skip-prot] \
         [--lib-override FILE:FROM:TO] deck.sp [more files...]"
    );
    exit(2)
}

#[tokio::main]
async fn main() {
    let mut opts = ParseOptions::default();
    let mut paths = Vec::new();
    let mut args = env::args().skip(1);
    while let Some(arg) = args.next() {
        match arg.as_str() {
            "--title" => {
                opts.title_line = match args.next().as_deref() {
                    Some("notdot") => TitleLine::NotDot,
                    Some("auto") => TitleLine::Auto,
                    Some("yes") => TitleLine::Yes,
                    Some("no") => TitleLine::No,
                    _ => usage(),
                }
            }
            "--skip-prot" => opts.skip_prot = true,
            "--lib-override" => {
                let Some(spec) = args.next() else { usage() };
                let parts: Vec<&str> = spec.split(':').collect();
                let [file, from, to] = parts.as_slice() else {
                    usage()
                };
                opts.lib_override.push(LibOverride {
                    file: PathBuf::from(file),
                    from: (*from).to_owned(),
                    to: (*to).to_owned(),
                });
            }
            _ => paths.push(PathBuf::from(arg)),
        }
    }
    if paths.is_empty() {
        usage();
    }
    let ids = paths.into_iter().map(|path| FileId::Include { path });
    let (parsed, files) = parse_top_multi_with(ids, &opts).await;

    let names: Vec<String> = parsed.inner.iter().map(|(id, _)| file_name(id)).collect();
    let mut out = String::new();
    // the files in the order of the deck: the top files, then the files
    // that each one includes, each file once
    let mut todo: Vec<ParsedId> = parsed.top_ids.iter().rev().copied().collect();
    let mut seen = HashSet::new();
    while let Some(id) = todo.pop() {
        if !seen.insert(id.0) {
            continue;
        }
        let ast = &parsed.inner[id.0].1;
        _ = writeln!(out, "file {}", names[id.0]);
        if let Some(t) = &ast.title {
            _ = writeln!(
                out,
                "  title-line skipped={} line=1:0+{} \"{}\"",
                t.skipped,
                t.line.len,
                escape(&t.message)
            );
        }
        if let Some(e) = &ast.after_end {
            _ = writeln!(
                out,
                "  after-end line={} start={} lines={}",
                e.line, e.start, e.lines
            );
        }
        if let Some(line) = ast.non_utf8 {
            _ = writeln!(out, "  non-utf8 line={line}");
        }
        let mut included = Vec::new();
        Dump {
            text: &files.inner[id.0],
            names: &names,
            out: &mut out,
        }
        .level(1, ast, &mut included);
        todo.extend(included.into_iter().rev());
    }
    for (k, matched) in parsed.lib_override_matched.iter().enumerate() {
        _ = writeln!(out, "lib-override#{k} matched={matched}");
    }
    print!("{out}");
}
