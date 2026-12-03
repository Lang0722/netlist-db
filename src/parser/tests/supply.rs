//! `ParseOptions::supply`: the caller gives the text of a file instead of
//! the parser reading it, and `decode_text` reads bytes as the parser does.
use super::*;
use super::{TempDir, error_lines, names, opts};
use crate::TitleLine;
use std::sync::{
    Mutex,
    atomic::{AtomicUsize, Ordering},
};

/// Parses the top file `path` with `supply`.
async fn parse_supplied(path: &Path, supply: SupplyText) -> (Parsed, Files) {
    let opts = ParseOptions {
        supply: Some(supply),
        ..opts(TitleLine::Auto)
    };
    parse_top_multi_with([FileId::Include { path: path.into() }].into_iter(), &opts).await
}

#[tokio::test]
async fn supplied_text_is_parsed() {
    let tmp = TempDir::new("supply");
    let main = tmp.write(
        "main.sp",
        "* t\n.inc 'a.sp'\n.inc 'b.sp'\n.lib 'l.lib' tt\nR1 a b 1\n",
    );
    tmp.write("a.sp", "R2 a b 2\n");
    tmp.write("b.sp", "R3 a b 3\n");
    tmp.write("l.lib", ".lib tt\nR4 a b 4\n.endl tt\n");
    let asked = Arc::new(Mutex::new(Vec::new()));
    let seen = asked.clone();
    let supply = SupplyText(Arc::new(move |path: &Path| {
        let name = path.file_name()?.to_string_lossy().into_owned();
        seen.lock().unwrap().push(name.clone());
        // `a.sp` has another text; a line is left out of it, so the error
        // is on line 2 of the text
        (name == "a.sp").then(|| Ok(decode_text(b"R5 a b 5\nR6 a\n".to_vec())))
    }));
    let (parsed, files) = parse_supplied(&main, supply).await;
    let a = parsed
        .inner
        .iter()
        .position(|(id, _)| id.path().ends_with("a.sp"))
        .unwrap();
    assert_eq!(files.inner[a], "R5 a b 5\nR6 a\n");
    assert_eq!(error_lines(&parsed), [2]);
    let (ast, _) = files.build(parsed);
    assert_eq!(names(&ast.instance), ["R5", "R3", "R4", "R1"]);
    // asked for each file read as a whole, not for the `.lib` section
    let mut asked = asked.lock().unwrap().clone();
    asked.sort();
    assert_eq!(asked, ["a.sp", "b.sp", "main.sp"]);
}

#[tokio::test]
async fn supplied_error_is_the_read_error() {
    let tmp = TempDir::new("supply_err");
    let main = tmp.write("main.sp", "* t\n.inc 'a.sp'\nR1 a b 1\n");
    tmp.write("a.sp", "R2 a b 2\n");
    let calls = Arc::new(AtomicUsize::new(0));
    let count = calls.clone();
    let supply = SupplyText(Arc::new(move |path: &Path| {
        count.fetch_add(1, Ordering::Relaxed);
        path.ends_with("a.sp")
            .then(|| Err(std::io::Error::other("supplied failure")))
    }));
    let (parsed, _) = parse_supplied(&main, supply).await;
    let include_error = parsed.inner[parsed.top_ids[0].0]
        .1
        .segments
        .iter()
        .find_map(|s| match s {
            Segment::Include { res, .. } => match res.get() {
                Some(Err(e)) => Some(e.err.to_string()),
                _ => None,
            },
            _ => None,
        })
        .expect("the include fails");
    assert!(
        include_error.contains("supplied failure"),
        "{include_error}"
    );
    assert_eq!(calls.load(Ordering::Relaxed), 2);
}

/// `decode_text` gives the text that the parser reads, and its notes, also
/// for a run of whole lines of the file.
#[tokio::test]
async fn decode_text_reads_as_the_parser() {
    let bytes: &[u8] = b"\xef\xbb\xbf* t\r\nR1 a b 1 // c\rR2 a\\\n b 2\nR\xe93 a\x0cb 3\n";
    let tmp = TempDir::new("decode_text");
    let main = tmp.write_bytes("main.sp", bytes);
    let (parsed, files) = parse_top_multi_with(
        [FileId::Include { path: main }].into_iter(),
        &opts(TitleLine::Auto),
    )
    .await;
    let d = decode_text(bytes.to_vec());
    assert_eq!(files.inner[parsed.top_ids[0].0], d.text);
    assert_eq!(d.text.lines().count(), 5);
    assert_eq!(
        (d.first_non_utf8, d.lone_cr.as_slice()),
        (Some(5), &[2][..])
    );
    // lines 3 and 4 (cut after the LF that ends line 4) read as those lines
    let part = decode_text(b"R2 a\\\n b 2\n".to_vec());
    let lines: Vec<&str> = d.text.lines().collect();
    assert_eq!(part.text.lines().collect::<Vec<_>>(), lines[2..4]);
}

/// A supplied text is the text after the `\` joins (`decode_text` makes
/// them): the parser does not join it again. A `\` at the end of a line of
/// a supplied text joins nothing.
#[tokio::test]
async fn supplied_text_is_joined_once() {
    let tmp = TempDir::new("supply_joined");
    let main = tmp.write("main.sp", "* t\n.inc 'a.sp'\nR1 a b 1\n");
    tmp.write("a.sp", "R2 a b 2\n");
    let supply = SupplyText(Arc::new(move |path: &Path| {
        let name = path.file_name()?.to_string_lossy().into_owned();
        (name == "a.sp").then(|| {
            Ok(DecodedText {
                text: "R5 a b \\\nR6 c d 6\n".to_owned(),
                first_non_utf8: None,
                lone_cr: Vec::new(),
            })
        })
    }));
    let (parsed, files) = parse_supplied(&main, supply).await;
    let a = parsed
        .inner
        .iter()
        .position(|(id, _)| id.path().ends_with("a.sp"))
        .unwrap();
    assert_eq!(files.inner[a], "R5 a b \\\nR6 c d 6\n");
}
