//! A block over the limit holds no more than the limit plus one line,
//! whatever it holds: R and C lines, or records.

use super::{BlockLimit, Scanner, Sink};
use crate::dspf::format::{
    Ahead, DspfNet, LineStart, Lines, ReadBlock, WantWords, lines::MAX_CHUNK, read_facts,
};

/// What a scan saw of each block.
#[derive(Default)]
struct Seen {
    blocks: Vec<SeenBlock>,
}

struct SeenBlock {
    net: DspfNet,
    /// The bytes that the block held when it ended.
    held: usize,
    /// The records held (the net's own first).
    records: usize,
    inst_pins: usize,
}

impl Sink for Seen {
    const TEXT: bool = true;

    fn block(&mut self, rb: ReadBlock<'_, '_>) {
        let b = rb.buf;
        self.blocks.push(SeenBlock {
            net: DspfNet::of(&rb),
            held: b.held_bytes(),
            records: b.records.len(),
            inst_pins: b.inst_pins.len(),
        });
    }
}

/// Scans `text` (written to a file for test `test`) with the limit
/// `limit`.
fn scan(test: &str, text: &str, limit: usize) -> Vec<SeenBlock> {
    let dir = std::env::temp_dir().join(format!("dspf-scan-{test}-{}", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    let path = dir.join("t.dspf");
    std::fs::write(&path, text).unwrap();
    let heads = read_facts(&path, WantWords::No).unwrap();
    let mut lines = Lines::open(&path, LineStart::FILE, Ahead::No).unwrap();
    let seen = Scanner::new(&heads.facts, Seen::default(), BlockLimit::at_most(limit))
        .run(&mut lines)
        .unwrap();
    std::fs::remove_dir_all(&dir).unwrap();
    seen.blocks
}

/// The `*|I` record of pin `A` of instance `XI<k>`.
fn inst_record(k: usize) -> String {
    format!("*|I (XI{k}:A XI{k} A I 0 0 0)\n")
}

const LIMIT: usize = 4096;
/// The bytes of the longest line here, with its names: a block holds at
/// most the limit plus that.
const LINE: usize = 200;

/// A block made only of records: once it is over the limit, the next
/// records are counted, not held.
#[test]
fn records_past_the_limit_are_counted() {
    let n = 5000;
    let mut text = String::from("*|DSPF 1.5\n.SUBCKT t A\n*|NET A 1e-15\n");
    for k in 0..n {
        text.push_str(&inst_record(k));
    }
    text.push_str(".ENDS\n");
    let blocks = scan("records", &text, LIMIT);
    let b = &blocks[0];
    assert!(b.net.unchecked);
    assert!(b.held <= LIMIT + LINE, "held {}", b.held);
    // every record is counted: held, or past the limit
    assert_eq!(b.net.pins, n as u32);
    assert_eq!(b.records - 1 + b.net.records_past_limit as usize, n);
    assert_eq!(b.inst_pins + b.net.records_past_limit as usize, n);
    assert!(b.net.records_past_limit as usize > n - 100);
    // the warning of the block says so
    let loc = crate::model::LocIdx { file: 0, line: 3 };
    let d = crate::dspf::diags::too_large(&[&b.net], loc).unwrap();
    let past = b.net.records_past_limit;
    assert!(
        d.message.ends_with(&format!(
            "; {past} of its `*|P`, `*|I` and `*|S` records came past that size and were counted, not read: the loader does not know the nodes that they name, and does not match them to pins"
        )),
        "{}",
        d.message
    );
}

/// Records after the block went over the limit by its R lines are
/// counted, not held; the records before it stay.
#[test]
fn records_after_an_overflow_are_counted() {
    let mut text = String::from("*|DSPF 1.5\n.SUBCKT t A\n*|NET A 1e-15\n*|P (A I 0 0 0)\n");
    text.push_str(&inst_record(0));
    let r = 2000;
    for k in 0..r {
        text.push_str(&format!("R{k} A:{k} A:{} 1\n", k + 1));
    }
    let s = 3000;
    for k in 0..s {
        text.push_str(&format!("*|S (A:{k} 0 0)\n"));
    }
    text.push_str(&inst_record(1));
    text.push_str(".ENDS\n*|NET B\n*|P (B I 0 0 0)\nR9 B B:1 1\n");
    let blocks = scan("after", &text, LIMIT);
    let a = &blocks[0];
    assert!(a.net.unchecked);
    assert!(a.held <= LIMIT + LINE, "held {}", a.held);
    // the own record, `*|P` and the first `*|I` came before the overflow
    assert_eq!((a.records, a.inst_pins), (3, 1));
    assert_eq!(a.net.records_past_limit, s + 1);
    assert_eq!((a.net.pins, a.net.r.count), (3, r as u64));
    // the next block starts afresh
    let b = &blocks[1];
    assert!(!b.net.unchecked);
    assert_eq!(
        (b.records, b.net.records_past_limit, b.net.r.count),
        (2, 0, 1)
    );
}

/// A limit is at most `BLOCK_LIMIT`, so the offsets of a block (under the
/// limit plus one line) fit a `u32`.
#[test]
fn a_limit_keeps_offsets_in_a_u32() {
    let BlockLimit(most) = BlockLimit::at_most(usize::MAX);
    assert_eq!(most, super::BLOCK_LIMIT);
    assert!(most + 2 * (MAX_CHUNK + (4 << 20)) < u32::MAX as usize);
}
