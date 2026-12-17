//! The speed and memory gate. Release only, run on purpose:
//!
//! ```sh
//! timeout 180 cargo test --release -p netlist-query --test perf -- --ignored --test-threads=1 --nocapture
//! ```
//!
//! The decks come from `query/benches/gen_big.py` and, for the DSPF gate,
//! `query/benches/gen_dspf.py` (python3). Peak memory is measured in a
//! child process for each deck (`perf_child`), so that the two decks do not
//! share one peak.

use netlist_query::{LoadOptions, NetView, Netlist, Page, SubcktSort};
use std::path::{Path, PathBuf};
use std::process::Command;
use std::time::{Duration, Instant};

const CHILD_ENV: &str = "NETLIST_PERF_DECK";

/// The deck of `gen_big.py` with `levels` more levels of groups (`unused`:
/// the top calls the cells, not the groups). The file
/// name has a hash of the script, so that an edit of the script makes a
/// new deck, and the deck is written under a temporary name first, so that
/// a run stopped while it writes leaves no cut deck.
fn deck(levels: u32, unused: bool) -> PathBuf {
    let script = Path::new(env!("CARGO_MANIFEST_DIR")).join("benches/gen_big.py");
    let mut h = std::hash::DefaultHasher::new();
    std::hash::Hash::hash(&std::fs::read(&script).unwrap(), &mut h);
    let dir = Path::new(env!("CARGO_TARGET_TMPDIR")).join("perf");
    std::fs::create_dir_all(&dir).unwrap();
    let path = dir.join(format!(
        "big_l{levels}{}_{:016x}.sp",
        if unused { "u" } else { "" },
        std::hash::Hasher::finish(&h)
    ));
    if !path.exists() {
        let part = path.with_extension("part");
        let ok = Command::new("python3")
            .arg(&script)
            .arg(&part)
            .args(["--levels", &levels.to_string()])
            .args(unused.then_some("--unused"))
            .status()
            .unwrap()
            .success();
        assert!(ok, "gen_big.py failed");
        std::fs::rename(&part, &path).unwrap();
    }
    path
}

/// The folder of the decks of `gen_dspf.py` with `nets` nets and
/// `parasitics` parasitic elements per net (`post.sp` includes the DSPF,
/// `pre.sp` back-annotates it), named with a hash of the script and
/// written under a temporary name first, as [`deck`].
fn dspf_decks(nets: u32, parasitics: u32) -> PathBuf {
    let script = Path::new(env!("CARGO_MANIFEST_DIR")).join("benches/gen_dspf.py");
    let mut h = std::hash::DefaultHasher::new();
    std::hash::Hash::hash(&std::fs::read(&script).unwrap(), &mut h);
    let dir = Path::new(env!("CARGO_TARGET_TMPDIR")).join("perf");
    std::fs::create_dir_all(&dir).unwrap();
    let path = dir.join(format!(
        "dspf_{nets}_{parasitics}_{:016x}",
        std::hash::Hasher::finish(&h)
    ));
    if !path.exists() {
        let part = path.with_extension("part");
        _ = std::fs::remove_dir_all(&part);
        let ok = Command::new("python3")
            .arg(&script)
            .args([nets.to_string(), parasitics.to_string()])
            .arg(&part)
            .status()
            .unwrap()
            .success();
        assert!(ok, "gen_dspf.py failed");
        std::fs::rename(&part, &path).unwrap();
    }
    path
}

/// The peak resident memory of this process, in bytes.
fn peak_rss() -> u64 {
    let mut u: libc::rusage = unsafe { std::mem::zeroed() };
    // SAFETY: `u` is a valid `rusage` for `getrusage` to fill.
    assert_eq!(unsafe { libc::getrusage(libc::RUSAGE_SELF, &mut u) }, 0);
    let max = u.ru_maxrss as u64;
    // bytes on macOS, KiB on Linux
    if cfg!(target_os = "macos") {
        max
    } else {
        max * 1024
    }
}

/// Loads `path` in a child process; its peak RSS in bytes.
fn child_rss(path: &Path) -> u64 {
    let out = Command::new(std::env::current_exe().unwrap())
        .args([
            "--ignored",
            "--exact",
            "perf_child",
            "--nocapture",
            "--test-threads=1",
        ])
        .env(CHILD_ENV, path)
        .output()
        .unwrap();
    let text = String::from_utf8_lossy(&out.stdout);
    text.lines()
        .find_map(|l| {
            l.split("PERF_RSS ")
                .nth(1)?
                .split_whitespace()
                .next()?
                .parse()
                .ok()
        })
        .unwrap_or_else(|| panic!("no PERF_RSS line: {text}"))
}

#[test]
#[ignore]
fn perf_child() {
    let Ok(path) = std::env::var(CHILD_ENV) else {
        return;
    };
    let net = Netlist::load(&LoadOptions::new(PathBuf::from(path))).unwrap();
    assert!(net.summary().expanded_devices.is_some());
    println!("PERF_RSS {}", peak_rss());
}

/// The memory of a DSPF does not grow with its parasitic lines: two files
/// with the same 50,000 nets, records and devices, with 8 and with 80
/// parasitic elements per net (about 25 MB and 170 MB), included and
/// back-annotated. The sizes are modest on purpose: the gate compares the
/// two counts, it does not need a big file, and even a loader that holds
/// the whole file (about 10x its size, as before the stream) stays under
/// 2 GB, so the gate is safe on a small machine.
///
/// The gate bounds the memory that the extra parasitic lines cost by the
/// size of those lines: less than a quarter of the extra bytes of the file
/// may show in the peak. The loader that held the whole file took 5 to 10
/// times those bytes. Measured on the development VM over nine runs: 5 to
/// 14 MB more for 145 MB more text (the reader's buffers and the larger
/// blocks, a cost that does not grow with the file: at 200,000 nets the two
/// peaks are equal). A ratio of the two peaks is not the test, because the
/// peaks are small here and that constant moves it by 5 to 18%.
#[test]
#[ignore]
fn perf_dspf_gate() {
    if cfg!(debug_assertions) {
        panic!("the perf gate runs in release: cargo test --release ...");
    }
    let few = dspf_decks(50_000, 8);
    let many = dspf_decks(50_000, 80);
    let mb = |b: u64| b as f64 / 1e6;
    let mut report = Vec::new();
    for deck in ["post.sp", "pre.sp"] {
        let (a, b) = (few.join(deck), many.join(deck));
        // (nothing is loaded here: a child keeps the peak of this process
        // across its exec on Linux, so this one must stay small)
        let size = |d: &Path| std::fs::metadata(d.join("big.dspf")).unwrap().len();
        assert!(
            size(&many) > 5 * size(&few),
            "the files differ in their parasitics"
        );
        let (rss_a, rss_b) = (child_rss(&a), child_rss(&b));
        report.push(format!(
            "{deck}: 8 per net {:.0} MB, 80 per net {:.0} MB ({:.2}x)",
            mb(rss_a),
            mb(rss_b),
            rss_b as f64 / rss_a as f64
        ));
        let extra_text = size(&many) - size(&few);
        assert!(
            4 * rss_b.saturating_sub(rss_a) < extra_text,
            "{deck}: memory grows with the parasitic lines: {rss_a} -> {rss_b} for {extra_text} more bytes of text"
        );
    }
    println!("PERF DSPF peak RSS {}", report.join("; "));
}

/// The physical view of a large net: the first page of the net of a
/// block of 200,000 parasitic elements (the file of `gen_dspf.py` with 4
/// nets, 32 MB; the view lists 300,003 pins). The view reads the block
/// again and looks up the statement of each of its parasitic lines; a
/// lookup that searched the block from its start made it quadratic.
/// Measured on the development VM: 0.6 s (peak memory 170 MB, so the gate
/// is safe on a small machine), where the quadratic lookup took 20 s, and
/// would take about 8 minutes for a block of a million lines.
#[test]
#[ignore]
fn perf_physical_view_gate() {
    if cfg!(debug_assertions) {
        panic!("the perf gate runs in release: cargo test --release ...");
    }
    let dir = dspf_decks(4, 200_000);
    let net = Netlist::load(&LoadOptions::new(dir.join("post.sp"))).unwrap();
    let page = Page::default();
    let (ni, t) = timed(|| {
        net.net_info("xtop", "n0", NetView::Physical, &page)
            .unwrap()
    });
    assert_eq!(ni.total, 300_003);
    println!(
        "PERF physical view of a net of 200,000 parasitics {:.3} s",
        t.as_secs_f64()
    );
    assert!(t < Duration::from_secs(3), "physical view {t:?}");
}

fn timed<T>(f: impl FnOnce() -> T) -> (T, Duration) {
    let t = Instant::now();
    let v = f();
    (v, t.elapsed())
}

#[test]
#[ignore]
fn perf_gate() {
    if cfg!(debug_assertions) {
        panic!("the perf gate runs in release: cargo test --release ...");
    }
    let base = deck(0, false);
    let ten = deck(1, false);
    let deep = deck(2, false);
    let control = deck(2, true);
    let (net, load) = timed(|| Netlist::load(&LoadOptions::new(base.clone())).unwrap());
    let s = net.summary();
    assert_eq!(s.expanded_instances, Some(10_000));
    assert_eq!(
        s.expanded_devices.as_ref().unwrap().values().sum::<u64>(),
        1_020_000
    );
    let page = Page::default();
    // each answer twice: the first question of the load (cold), then again
    let (rows, t_list) = timed(|| net.list_subckts(None, SubcktSort::Copies, &page).unwrap());
    let (_, w_list) = timed(|| net.list_subckts(None, SubcktSort::Copies, &page).unwrap());
    assert_eq!(rows.total, 1000);
    let (_, t_info) = timed(|| net.element_info("x5_3.m7").unwrap());
    let (_, w_info) = timed(|| net.element_info("x5_3.m7").unwrap());
    let (ep, t_resolve) = timed(|| net.resolve_element("x5_3.m7").unwrap());
    let (_, w_resolve) = timed(|| net.resolve_element("x5_3.m7").unwrap());
    let (mp, t_model) = timed(|| net.resolve_model("x5_3.m7", &[], &page).unwrap());
    let (_, w_model) = timed(|| net.resolve_model("x5_3.m7", &[], &page).unwrap());
    assert!(mp.card.is_some(), "{mp:?}");
    // parhier GLOBAL (the default): the top-level `.param wn=1u` wins over
    // the `X` line's `wn=2u`
    let w = ep.params.iter().find(|p| p.name.eq_ignore_ascii_case("w"));
    assert!(
        w.and_then(|p| p.value)
            .is_some_and(|v| (v - 1e-6).abs() < 1e-12),
        "{w:?}"
    );
    let (ni, t_net) = timed(|| net.net_info("x5_3", "n4", NetView::Logical, &page).unwrap());
    let (_, w_net) = timed(|| net.net_info("x5_3", "n4", NetView::Logical, &page).unwrap());
    assert_eq!(ni.total, 3);
    let base_rss = child_rss(&base);
    let ten_rss = child_rss(&ten);
    let deep_rss = child_rss(&deep);
    let control_rss = child_rss(&control);
    for (path, instances) in [(&ten, 110_000), (&deep, 1_110_000), (&control, 10_000)] {
        let net = Netlist::load(&LoadOptions::new(path.clone())).unwrap();
        assert_eq!(
            net.summary().expanded_instances,
            Some(instances),
            "{path:?}"
        );
    }
    let mb = |b: u64| b as f64 / 1e6;
    let answers = [
        ("list_subckts", t_list, w_list),
        ("element_info", t_info, w_info),
        ("resolve_element", t_resolve, w_resolve),
        ("resolve_model", t_model, w_model),
        ("net_info", t_net, w_net),
    ];
    let times: Vec<String> = answers
        .iter()
        .map(|(what, cold, warm)| {
            format!(
                "{what} {:.3} ms, again {:.3} ms",
                cold.as_secs_f64() * 1e3,
                warm.as_secs_f64() * 1e3
            )
        })
        .collect();
    println!(
        "PERF load {:.3} s; {}; peak RSS base {:.0} MB, 10x instances {:.0} MB ({:.2}x); 111x instances {:.0} MB vs the same lines unused {:.0} MB ({:.2}x)",
        load.as_secs_f64(),
        times.join("; "),
        mb(base_rss),
        mb(ten_rss),
        ten_rss as f64 / base_rss as f64,
        mb(deep_rss),
        mb(control_rss),
        deep_rss as f64 / control_rss as f64
    );
    assert!(load < Duration::from_secs(1), "load {load:?}");
    for (what, cold, warm) in answers {
        assert!(cold < Duration::from_millis(10), "{what} {cold:?}");
        assert!(warm < Duration::from_millis(10), "{what} again {warm:?}");
    }
    // the gate: one more level (10x the instances, about 10% more
    // lines) needs less than 1.3x the memory
    assert!(
        (ten_rss as f64) < 1.3 * base_rss as f64,
        "memory scales with the expanded count: {base_rss} -> {ten_rss}"
    );
    // the same lines with 1.1M expanded instances and with 10,000: the
    // memory is the memory of the lines
    assert!(
        (deep_rss as f64) < 1.1 * control_rss as f64,
        "memory scales with the expanded count: {control_rss} -> {deep_rss}"
    );
}
