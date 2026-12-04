//! The lines of a file read as a stream ([`Lines`]): the bytes are read in
//! chunks of whole lines and each chunk is decoded as the parser decodes a
//! file (`netlist_db::parser::decode_text`), so a line here is the line
//! that the parser reads, with its number in the file and the byte offset
//! where it starts.
//!
//! A chunk is cut after a line end (a LF, or a CR that no LF follows) that
//! ends no `\` join, at least [`CHUNK`] bytes in when the lines allow it.
//! Bytes with no such cut in [`MAX_CHUNK`] (a line that long, or a run of
//! lines that `\` joins) are an error (`io::ErrorKind::InvalidData`), not
//! a chunk without bound; the end of the file is one chunk. So a chunk,
//! and a line, is at most [`MAX_CHUNK`] plus [`CHUNK`] bytes, and the
//! offsets in a chunk fit a `u32`.
//! Line numbers are `u32`: a file of more lines is an error too.
//!
//! [`Ahead::Thread`]: a thread reads and decodes the next chunk while the
//! lines of one are read (a whole pass over a file). Memory: the chunk
//! being read, one decoded ahead, the one being decoded and the bytes read
//! after it. An error or a panic of the thread reaches the reader as an
//! error, and the thread is joined when the lines are dropped.
//! [`Ahead::No`]: the chunks are read on the caller's thread (a read of
//! one block, or a few lines, where a thread would not pay).

use netlist_db::parser::decode_text;
use std::{
    fs::File,
    io::{self, Read, Seek, SeekFrom},
    path::Path,
    sync::mpsc::{Receiver, sync_channel},
    thread::JoinHandle,
};

/// The bytes read at a time.
const CHUNK: usize = 4 << 20;

/// The most bytes of a chunk: a chunk is cut by then.
pub(crate) const MAX_CHUNK: usize = 64 << 20;

/// A place to start reading at: the byte offset of the start of a line,
/// and its number (from 1).
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub(crate) struct LineStart {
    pub(crate) offset: u64,
    pub(crate) line: u32,
}

impl LineStart {
    /// The start of a file.
    pub(crate) const FILE: LineStart = LineStart { offset: 0, line: 1 };
}

/// One decoded line.
#[derive(Debug, Clone, Copy)]
pub(crate) struct Line<'a> {
    /// The line number in the file (from 1).
    pub(crate) number: u32,
    /// The line without its line end (and without the CR of a CR LF).
    pub(crate) body: &'a str,
    /// The line with its line end, as the parser's text holds it.
    pub(crate) full: &'a str,
    /// Where the line starts in the file.
    pub(crate) start: LineStart,
}

/// What the decoding found to report, by line of the file.
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub(crate) struct DecodeNotes {
    /// The first line with a byte that is not UTF-8.
    pub(crate) first_non_utf8: Option<u32>,
    /// The first line that a lone CR ends.
    pub(crate) first_lone_cr: Option<u32>,
}

/// Whether the next chunk is read on a thread of its own.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum Ahead {
    Thread,
    No,
}

/// One chunk of whole lines, decoded.
#[derive(Default)]
struct Chunk {
    text: String,
    /// The offset of the start of each of its lines in the file bytes of
    /// the chunk.
    starts: Vec<u32>,
    /// The file bytes of the chunk.
    len: u64,
    /// What its decoding reported, by line of the chunk (from 1).
    first_non_utf8: Option<u32>,
    first_lone_cr: Option<u32>,
}

/// Reads a file in chunks of whole lines.
struct Chunker {
    file: File,
    /// Bytes read after the last chunk.
    pending: Vec<u8>,
    eof: bool,
}

impl Chunker {
    /// The next chunk: whole lines (see the module doc); `None` at the end
    /// of the file.
    fn next(&mut self) -> io::Result<Option<Chunk>> {
        let cut = loop {
            if self.pending.len() >= CHUNK
                && let Some(cut) = cut_point(&self.pending)
            {
                break cut;
            }
            if self.eof {
                if self.pending.is_empty() {
                    return Ok(None);
                }
                break self.pending.len();
            }
            if self.pending.len() >= MAX_CHUNK {
                return Err(io::Error::new(
                    io::ErrorKind::InvalidData,
                    format!(
                        "no line ends in {} MiB (a line that long, or a run of lines that `\\` joins): the file is not read",
                        MAX_CHUNK >> 20
                    ),
                ));
            }
            self.fill()?;
        };
        let rest = self.pending[cut..].to_vec();
        let mut bytes = std::mem::replace(&mut self.pending, rest);
        bytes.truncate(cut);
        let mut starts = Vec::new();
        line_starts(&bytes, &mut starts);
        let len = bytes.len() as u64;
        let decoded = decode_text(bytes);
        Ok(Some(Chunk {
            text: decoded.text,
            starts,
            len,
            first_non_utf8: decoded.first_non_utf8,
            first_lone_cr: decoded.lone_cr.first().copied(),
        }))
    }

    /// Reads more bytes into `pending`.
    fn fill(&mut self) -> io::Result<()> {
        let at = self.pending.len();
        self.pending.resize(at + CHUNK, 0);
        let mut got = 0;
        while got < CHUNK {
            match self.file.read(&mut self.pending[at + got..]) {
                Ok(0) => {
                    self.eof = true;
                    break;
                }
                Ok(n) => got += n,
                Err(e) if e.kind() == io::ErrorKind::Interrupted => {}
                Err(e) => return Err(e),
            }
        }
        self.pending.truncate(at + got);
        Ok(())
    }
}

/// Where the chunks come from.
enum Chunks {
    /// The reading thread: a chunk, an error, or `None` at the end of the
    /// file. The channel closes with no `None` only when the thread
    /// panicked.
    Thread {
        rx: Option<Receiver<io::Result<Option<Chunk>>>>,
        thread: Option<JoinHandle<()>>,
    },
    Here(Chunker),
}

impl Chunks {
    fn next(&mut self) -> io::Result<Option<Chunk>> {
        match self {
            Chunks::Here(c) => c.next(),
            Chunks::Thread { rx, thread } => {
                let got = rx.as_ref().map(Receiver::recv);
                match got {
                    Some(Ok(msg)) => msg,
                    // the channel closed: the thread ended with no `None`
                    _ => {
                        rx.take();
                        let panic = thread.take().map(JoinHandle::join);
                        Err(io::Error::other(match panic {
                            Some(Err(p)) => format!(
                                "the thread that reads the file stopped: {}",
                                p.downcast_ref::<&str>()
                                    .copied()
                                    .or(p.downcast_ref::<String>().map(String::as_str))
                                    .unwrap_or("a panic")
                            ),
                            _ => "the thread that reads the file stopped".to_owned(),
                        }))
                    }
                }
            }
        }
    }
}

impl Drop for Chunks {
    /// Stops and joins the reading thread: with the receiver dropped, its
    /// next send fails and it returns.
    fn drop(&mut self) {
        if let Chunks::Thread { rx, thread } = self {
            rx.take();
            if let Some(t) = thread.take() {
                _ = t.join();
            }
        }
    }
}

/// A file read line by line.
pub(crate) struct Lines {
    chunks: Chunks,
    /// The current chunk, and the next line in it.
    chunk: Chunk,
    pos: usize,
    /// The line number of the next line.
    line: u32,
    /// The file offset and the line number of the first line of the
    /// current chunk.
    chunk_offset: u64,
    chunk_line: u32,
    notes: DecodeNotes,
    /// The end of the file was read.
    done: bool,
}

impl Lines {
    /// Reads `path` from `at`.
    pub(crate) fn open(path: &Path, at: LineStart, ahead: Ahead) -> io::Result<Lines> {
        let mut file = File::open(path)?;
        if at.offset > 0 {
            file.seek(SeekFrom::Start(at.offset))?;
        }
        let mut chunker = Chunker {
            file,
            pending: Vec::new(),
            eof: false,
        };
        let chunks = match ahead {
            Ahead::No => Chunks::Here(chunker),
            Ahead::Thread => {
                let (tx, rx) = sync_channel(1);
                let thread = std::thread::spawn(move || {
                    loop {
                        let next = chunker.next();
                        let last = !matches!(next, Ok(Some(_)));
                        // (the lines were dropped when the send fails)
                        if tx.send(next).is_err() || last {
                            return;
                        }
                    }
                });
                Chunks::Thread {
                    rx: Some(rx),
                    thread: Some(thread),
                }
            }
        };
        Ok(Lines {
            chunks,
            chunk: Chunk::default(),
            pos: 0,
            line: at.line,
            chunk_offset: at.offset,
            chunk_line: at.line,
            notes: DecodeNotes::default(),
            done: false,
        })
    }

    /// The notes of the decoding of the lines read so far.
    pub(crate) fn notes(&self) -> DecodeNotes {
        self.notes
    }

    /// The next line, `None` at the end of the file.
    pub(crate) fn next_line(&mut self) -> io::Result<Option<Line<'_>>> {
        if self.pos >= self.chunk.text.len() && !self.next_chunk()? {
            return Ok(None);
        }
        let rest = &self.chunk.text[self.pos..];
        let len = rest.find('\n').map_or(rest.len(), |n| n + 1);
        let full = &rest[..len];
        let body = full.strip_suffix('\n').unwrap_or(full);
        let body = body.strip_suffix('\r').unwrap_or(body);
        let number = self.line;
        let k = (number - self.chunk_line) as usize;
        // the decoding keeps the line ends of the bytes (a lone CR is a
        // LF, a `\` join moves its line ends after the statement), so the
        // decoded lines of a chunk are its lines; a decoding that broke
        // that would place the next reads at the wrong offsets
        let Some(&at) = self.chunk.starts.get(k) else {
            return Err(io::Error::new(
                io::ErrorKind::InvalidData,
                format!(
                    "line {number}: the decoded text of the file has more lines than its bytes"
                ),
            ));
        };
        let at = u64::from(at);
        let start = LineStart {
            offset: self.chunk_offset + at,
            line: number,
        };
        self.pos += len;
        self.line = self.line.checked_add(1).ok_or_else(|| {
            io::Error::new(
                io::ErrorKind::InvalidData,
                format!("the file has more than {} lines", u32::MAX - 1),
            )
        })?;
        Ok(Some(Line {
            number,
            body,
            full,
            start,
        }))
    }

    /// Takes the next chunk. `false` at the end of the file.
    fn next_chunk(&mut self) -> io::Result<bool> {
        if self.done {
            return Ok(false);
        }
        let Some(chunk) = self.chunks.next()? else {
            self.done = true;
            return Ok(false);
        };
        self.chunk_offset += self.chunk.len;
        self.chunk_line = self.line;
        let first = self.line - 1;
        if self.notes.first_non_utf8.is_none() {
            self.notes.first_non_utf8 = chunk.first_non_utf8.map(|l| first + l);
        }
        if self.notes.first_lone_cr.is_none() {
            self.notes.first_lone_cr = chunk.first_lone_cr.map(|l| first + l);
        }
        self.chunk = chunk;
        self.pos = 0;
        Ok(true)
    }
}

/// Where to cut `bytes` into a chunk of whole lines: after the last line
/// end (a LF, or a CR that a byte other than LF follows: the decoding
/// reads it as a line end) of a line that does not join the next one
/// ([`joins_next`]).
fn cut_point(bytes: &[u8]) -> Option<usize> {
    let mut end = bytes.len();
    while let Some(at) = bytes[..end].iter().rposition(|&b| b == b'\n' || b == b'\r') {
        end = at;
        let line = match bytes[at] {
            b'\n' => bytes[..at].strip_suffix(b"\r").unwrap_or(&bytes[..at]),
            // a CR at the end of the bytes read can be the CR of a CR LF
            _ if matches!(bytes.get(at + 1), Some(&b) if b != b'\n') => &bytes[..at],
            _ => continue,
        };
        if !joins_next(line) {
            return Some(at + 1);
        }
    }
    None
}

/// The line `line` (without its line end) ends with a `\` that may join
/// the next line: the trimming rule of the parser's join
/// (`join_continued_lines` trims Unicode white space, after the decoding
/// removed the byte order marks; a byte that is not UTF-8 is no white
/// space). It reads the line from its end, a character at a time, so its
/// cost is that of the white space at the end of the line. It does not ask
/// whether the line is a comment, which the join does: a line that does
/// not join may be read as one that does, which only cuts the chunk
/// earlier.
fn joins_next(line: &[u8]) -> bool {
    let mut end = line.len();
    loop {
        // the last character: from the last byte in the last 4 that is no
        // continuation byte
        let Some(from) = (end.saturating_sub(4)..end)
            .rev()
            .find(|&i| line[i] & 0xC0 != 0x80)
        else {
            return false;
        };
        let Some(c) = std::str::from_utf8(&line[from..end])
            .ok()
            .and_then(|s| s.chars().next())
        else {
            // a byte that is not UTF-8
            return false;
        };
        match c {
            '\\' => return true,
            c if c.is_whitespace() || c == '\u{feff}' => end = from,
            _ => return false,
        }
    }
}

/// Appends to `starts` the offset of the start of each line of `bytes`: a
/// line ends at a LF, or at a CR that no LF follows (the decoding reads it
/// as a line end). `bytes` is a chunk: at most [`MAX_CHUNK`] plus
/// [`CHUNK`] bytes.
fn line_starts(bytes: &[u8], starts: &mut Vec<u32>) {
    let at = |k: usize| u32::try_from(k).expect("a chunk is under 4 GiB");
    starts.push(0);
    let mut k = 0;
    while let Some(n) = bytes[k..].iter().position(|&b| b == b'\n' || b == b'\r') {
        let end = k + n;
        k = end + 1;
        if bytes[end] == b'\r' && bytes.get(k) == Some(&b'\n') {
            continue;
        }
        if k < bytes.len() {
            starts.push(at(k));
        }
    }
}

#[cfg(test)]
mod tests {
    use super::{Ahead, LineStart, Lines, cut_point, line_starts};

    #[test]
    fn cut_after_whole_lines() {
        assert_eq!(cut_point(b"a\nb\nc"), Some(4));
        // a line that ends with `\` joins the next one
        assert_eq!(cut_point(b"a\nb \\\r\nc"), Some(2));
        assert_eq!(cut_point(b"a \\\nb"), None);
        // a lone CR ends a line; a CR at the end can be that of a CR LF
        assert_eq!(cut_point(b"a\rb\rc"), Some(4));
        assert_eq!(cut_point(b"a\rb\r"), Some(2));
        // the trimming of the parser's join: Unicode white space (a
        // no-break space) and a byte order mark; a byte that is not UTF-8
        // is no white space
        assert_eq!(cut_point(b"a\nb \\\xc2\xa0\nc"), Some(2));
        assert_eq!(cut_point(b"a\nb \\\xef\xbb\xbf\nc"), Some(2));
        assert_eq!(cut_point(b"a\nb \\\xff\nc"), Some(7));
        let mut s = Vec::new();
        line_starts(b"a\r\nb\rc\nd", &mut s);
        assert_eq!(s, [0, 3, 5, 7]);
    }

    #[test]
    fn lines_numbers_and_offsets() {
        let dir = std::env::temp_dir().join(format!("dspf-lines-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let path = dir.join("f.sp");
        std::fs::write(&path, b"\xef\xbb\xbf* a\r\nb\rc \\\nd\n\xe9\n").unwrap();
        for ahead in [Ahead::Thread, Ahead::No] {
            let mut lines = Lines::open(&path, LineStart::FILE, ahead).unwrap();
            let mut got = Vec::new();
            while let Some(l) = lines.next_line().unwrap() {
                got.push((l.number, l.body.to_owned()));
                got.push((l.start.offset as u32, String::new()));
            }
            assert_eq!(
                got,
                [
                    (1, "* a".to_owned()),
                    (0, String::new()),
                    (2, "b".to_owned()),
                    (8, String::new()),
                    (3, "c  d".to_owned()),
                    (10, String::new()),
                    (4, String::new()),
                    (14, String::new()),
                    (5, "\u{F7E9}".to_owned()),
                    (16, String::new()),
                ]
            );
            assert_eq!(
                (lines.notes().first_non_utf8, lines.notes().first_lone_cr),
                (Some(5), Some(2))
            );
        }
        // from a line start
        let mut lines = Lines::open(&path, LineStart { offset: 8, line: 2 }, Ahead::No).unwrap();
        assert_eq!(lines.next_line().unwrap().unwrap().body, "b");
        std::fs::remove_dir_all(&dir).unwrap();
    }

    /// A file with CR line ends only is cut into chunks like any other,
    /// and its lines are those of the parser.
    #[test]
    fn lone_cr_file_in_chunks() {
        let dir = std::env::temp_dir().join(format!("dspf-cr-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let path = dir.join("f.sp");
        let line = format!("* {}\r", "x".repeat(100));
        let n = (super::CHUNK / line.len()) * 3;
        std::fs::write(&path, line.repeat(n)).unwrap();
        let mut lines = Lines::open(&path, LineStart::FILE, Ahead::Thread).unwrap();
        let mut count = 0_usize;
        let mut last = LineStart::FILE;
        while let Some(l) = lines.next_line().unwrap() {
            count += 1;
            last = l.start;
        }
        assert_eq!(count, n);
        assert_eq!(last.offset, ((n - 1) * line.len()) as u64);
        std::fs::remove_dir_all(&dir).unwrap();
    }

    /// A panic of the reading thread is an error of the read, not the end
    /// of the file.
    #[test]
    fn a_panic_of_the_reader_is_an_error() {
        let (tx, rx) = std::sync::mpsc::sync_channel::<std::io::Result<Option<super::Chunk>>>(1);
        let thread = std::thread::spawn(move || {
            let _tx = tx;
            panic!("a test panic");
        });
        let mut chunks = super::Chunks::Thread {
            rx: Some(rx),
            thread: Some(thread),
        };
        let err = chunks.next().err().expect("an error");
        assert!(err.to_string().contains("a test panic"), "{err}");
    }

    /// A run of lines that `\` joins with no end in `MAX_CHUNK` bytes is
    /// an error, not one chunk without bound.
    #[test]
    fn no_line_end_is_an_error() {
        let dir = std::env::temp_dir().join(format!("dspf-join-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let path = dir.join("f.sp");
        let line = format!("R1 a b {} \\\n", "x".repeat(1000));
        std::fs::write(&path, line.repeat(super::MAX_CHUNK / line.len() + 2)).unwrap();
        for ahead in [Ahead::Thread, Ahead::No] {
            let mut lines = Lines::open(&path, LineStart::FILE, ahead).unwrap();
            let err = loop {
                match lines.next_line() {
                    Ok(Some(_)) => {}
                    Ok(None) => panic!("no error"),
                    Err(e) => break e,
                }
            };
            assert_eq!(err.kind(), std::io::ErrorKind::InvalidData, "{err}");
        }
        std::fs::remove_dir_all(&dir).unwrap();
    }
}
