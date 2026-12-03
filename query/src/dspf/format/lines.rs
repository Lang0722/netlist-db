//! The lines of a file read as a stream: the bytes are read in chunks of
//! whole lines and each chunk is decoded as the parser decodes a file
//! (`netlist_db::parser::decode_text`), so a line here is the line that the
//! parser reads, with its number in the file and the byte offset where it
//! starts. A thread reads and decodes the next chunk while the lines of
//! one are read. Memory: three chunks (and the longest line).

use netlist_db::parser::decode_text;
use std::{
    fs::File,
    io::{self, Read, Seek, SeekFrom},
    path::Path,
    sync::mpsc::{Receiver, sync_channel},
};

/// The bytes read at a time.
const CHUNK: usize = 4 << 20;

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

/// One chunk of whole lines, decoded.
struct Chunk {
    text: String,
    /// The offset of the start of each of its lines in the file bytes of
    /// the chunk (empty when the chunk decodes to its own bytes: the
    /// offsets are those of its text).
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
    /// The next chunk: whole lines, cut after a LF that ends no `\` join;
    /// `None` at the end of the file.
    fn next(&mut self) -> io::Result<Option<Chunk>> {
        let cut = loop {
            if let Some(cut) = cut_point(&self.pending) {
                break cut;
            }
            if self.eof {
                if self.pending.is_empty() {
                    return Ok(None);
                }
                break self.pending.len();
            }
            self.fill()?;
        };
        let rest = self.pending.split_off(cut);
        let bytes = std::mem::replace(&mut self.pending, rest);
        let len = bytes.len() as u64;
        let raw = bytes.clone();
        let decoded = decode_text(bytes);
        let mut starts = Vec::new();
        if decoded.text.as_bytes() != raw {
            line_starts(&raw, &mut starts);
        }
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

/// A file read line by line. A thread of its own reads and decodes the
/// file a chunk ahead of the lines given.
pub(crate) struct Lines {
    chunks: Receiver<io::Result<Chunk>>,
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
}

impl Lines {
    /// Reads `path` from `at`.
    pub(crate) fn open(path: &Path, at: LineStart) -> io::Result<Lines> {
        let mut file = File::open(path)?;
        if at.offset > 0 {
            file.seek(SeekFrom::Start(at.offset))?;
        }
        let (tx, chunks) = sync_channel(1);
        let mut chunker = Chunker {
            file,
            pending: Vec::new(),
            eof: false,
        };
        std::thread::spawn(move || {
            loop {
                let next = chunker.next().transpose();
                let last = !matches!(next, Some(Ok(_)));
                // (the lines were dropped when the send fails)
                if next.is_none_or(|n| tx.send(n).is_err()) || last {
                    return;
                }
            }
        });
        Ok(Lines {
            chunks,
            chunk: Chunk {
                text: String::new(),
                starts: Vec::new(),
                len: 0,
                first_non_utf8: None,
                first_lone_cr: None,
            },
            pos: 0,
            line: at.line,
            chunk_offset: at.offset,
            chunk_line: at.line,
            notes: DecodeNotes::default(),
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
        let at = if self.chunk.starts.is_empty() {
            self.pos as u64
        } else {
            let k = (number - self.chunk_line) as usize;
            u64::from(self.chunk.starts.get(k).copied().unwrap_or(0))
        };
        let start = LineStart {
            offset: self.chunk_offset + at,
            line: number,
        };
        self.pos += len;
        self.line += 1;
        Ok(Some(Line {
            number,
            body,
            full,
            start,
        }))
    }

    /// Takes the next chunk from the reading thread. `false` at the end of
    /// the file.
    fn next_chunk(&mut self) -> io::Result<bool> {
        let Ok(chunk) = self.chunks.recv() else {
            return Ok(false);
        };
        let chunk = chunk?;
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

/// Where to cut `bytes` into a chunk of whole lines: after the last LF that
/// ends a line with no `\` at its end (which would join the next line).
fn cut_point(bytes: &[u8]) -> Option<usize> {
    let mut end = bytes.len();
    while let Some(lf) = bytes[..end].iter().rposition(|&b| b == b'\n') {
        let line = bytes[..lf].strip_suffix(b"\r").unwrap_or(&bytes[..lf]);
        if !line.trim_ascii_end().ends_with(b"\\") {
            return Some(lf + 1);
        }
        end = lf;
    }
    None
}

/// Appends to `starts` the offset of the start of each line of `bytes`: a
/// line ends at a LF, or at a CR that no LF follows (the decoding reads it
/// as a line end).
fn line_starts(bytes: &[u8], starts: &mut Vec<u32>) {
    starts.push(0);
    let mut k = 0;
    while let Some(n) = bytes[k..].iter().position(|&b| b == b'\n' || b == b'\r') {
        let at = k + n;
        k = at + 1;
        if bytes[at] == b'\r' && bytes.get(k) == Some(&b'\n') {
            continue;
        }
        if k < bytes.len() {
            starts.push(u32::try_from(k).expect("a chunk is under 4 GiB"));
        }
    }
}

#[cfg(test)]
mod tests {
    use super::{LineStart, Lines, cut_point, line_starts};

    #[test]
    fn cut_after_whole_lines() {
        assert_eq!(cut_point(b"a\nb\nc"), Some(4));
        // a line that ends with `\` joins the next one
        assert_eq!(cut_point(b"a\nb \\\r\nc"), Some(2));
        assert_eq!(cut_point(b"a \\\nb"), None);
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
        let mut lines = Lines::open(&path, LineStart::FILE).unwrap();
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
        // from a line start
        let mut lines = Lines::open(&path, LineStart { offset: 8, line: 2 }).unwrap();
        assert_eq!(lines.next_line().unwrap().unwrap().body, "b");
        std::fs::remove_dir_all(&dir).unwrap();
    }
}
