//! Tests of the parser through whole files, and the helpers they share.
use super::*;
pub(super) use crate::tests::support::TempDir;
use crate::tests::support::init_logger;

/// Whole decks: recovery from statements that fail.
mod recover;

/// Whole decks: `.param` functions, `.global`, `.prot` regions, `.alter`,
/// the title line, `.lib` overrides and analysis commands.
mod statements_and_options;

/// `.lib` override triples, `.endl` in comments, deep `.subckt` nesting,
/// `.macro`/`.eom`, and the title line.
mod lib_nesting_title;

/// The lines after `.end`, and files that are not valid UTF-8.
mod end_and_utf8;

/// The options of the tests here, which are those of `netlist-query`
pub(super) fn opts(title_line: TitleLine) -> ParseOptions {
    ParseOptions {
        title_line,
        lib_override: Vec::new(),
        skip_prot: true,
    }
}

/// Writes `text` to a file in a temp dir (named after `tag`) and parses it as
/// a top file whose line 1 is parsed.
pub(super) async fn parse_text(tag: &str, text: &str) -> (Parsed, Files) {
    let dir = TempDir::new(tag);
    let path = dir.write("deck.sp", text);
    let opts = opts(TitleLine::No);
    parse_top_multi_with([FileId::Include { path }].into_iter(), &opts).await
}

/// Every recorded error, including subckt bodies.
pub(super) fn errors(parsed: &Parsed) -> Vec<&ParseError> {
    fn walk<'p>(ast: &'p ASTBuilder, out: &mut Vec<&'p ParseError>) {
        for seg in &ast.segments {
            if let Segment::Local(local) = seg {
                out.extend(local.errors.iter());
                for s in &local.subckt {
                    walk(&s.ast, out);
                }
            }
        }
    }
    let mut out = Vec::new();
    for (_, ast) in &parsed.inner {
        walk(ast, &mut out);
    }
    out
}

/// `(line, byte offset)` of every recorded error, including subckt bodies.
pub(super) fn error_pos(parsed: &Parsed) -> Vec<(u32, usize)> {
    errors(parsed)
        .into_iter()
        .map(|e| e.pos.map_or((0, usize::MAX), |p| (p.line_num, p.start)))
        .collect()
}

/// The message of every recorded error, including subckt bodies.
pub(super) fn error_msgs(parsed: &Parsed) -> Vec<String> {
    errors(parsed)
        .into_iter()
        .map(|e| e.err.to_string())
        .collect()
}

/// Line numbers of every recorded error, including subckt bodies.
pub(super) fn error_lines(parsed: &Parsed) -> Vec<u32> {
    error_pos(parsed)
        .into_iter()
        .map(|(line, _)| line)
        .collect()
}

pub(super) fn names(instances: &[crate::instance::Instance]) -> Vec<String> {
    instances.iter().map(|x| x.name.to_string()).collect()
}

#[tokio::test]
async fn test_top() {
    init_logger();
    let (parsed, files) = parse_top_multi(
        [FileId::Include {
            path: PathBuf::from("tests/top.sp"),
        }]
        .into_iter(),
    )
    .await;
    println!("{parsed:?}");
    println!("{files:?}");
}
