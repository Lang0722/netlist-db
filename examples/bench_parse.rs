// cargo run --release --example bench_parse -- [--repeat N] deck.sp [more files...]
//
// Parses a deck (the parse alone, without building the netlist) and prints
// how long it took. The C++ front end in `cpp/` has the same tool,
// `spice_bench`: the two are compared in `cpp/README.md`.
use netlist_db::{FileId, ParseOptions, parser::parse_top_multi_with};
use std::{env, path::PathBuf, time::Instant};

/// The peak resident memory of this process, in MB
fn peak_memory_mb() -> Option<u64> {
    let status = std::fs::read_to_string("/proc/self/status").ok()?;
    let line = status.lines().find(|l| l.starts_with("VmHWM:"))?;
    let kb: u64 = line.split_whitespace().nth(1)?.parse().ok()?;
    Some(kb / 1024)
}

#[tokio::main]
async fn main() {
    let mut repeat = 1;
    let mut paths = Vec::new();
    let mut args = env::args().skip(1);
    while let Some(arg) = args.next() {
        if arg == "--repeat" {
            repeat = args.next().and_then(|n| n.parse().ok()).unwrap_or(1);
        } else {
            paths.push(PathBuf::from(arg));
        }
    }
    let opts = ParseOptions::default();
    for _ in 0..repeat {
        let ids = paths
            .iter()
            .map(|path| FileId::Include { path: path.clone() });
        let start = Instant::now();
        let (parsed, files) = parse_top_multi_with(ids, &opts).await;
        let seconds = start.elapsed().as_secs_f64();
        let bytes: usize = files.inner.iter().map(String::len).sum();
        println!(
            "parse {seconds:.3} s: {} files, {:.1} MB",
            parsed.inner.len(),
            bytes as f64 / 1e6
        );
    }
    if let Some(mb) = peak_memory_mb() {
        println!("peak memory {mb} MB");
    }
}
