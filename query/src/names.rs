//! Matching names: the fast hash maps for keys made of symbols and ids
//! ([`FxMap`], [`FxSet`]), the glob filter of the list queries and the
//! close names that a "not found" answer suggests.

pub(crate) use rustc_hash::{FxHashMap as FxMap, FxHashSet as FxSet};

/// Case-insensitive glob match (`*`, `?`) of the whole `text`.
pub(crate) fn glob(pattern: &[u8], text: &[u8]) -> bool {
    let (mut p, mut t) = (0, 0);
    let mut star: Option<(usize, usize)> = None;
    while t < text.len() {
        if p < pattern.len() && (pattern[p] == b'?' || pattern[p].eq_ignore_ascii_case(&text[t])) {
            p += 1;
            t += 1;
        } else if p < pattern.len() && pattern[p] == b'*' {
            star = Some((p, t));
            p += 1;
        } else if let Some((sp, st)) = star {
            p = sp + 1;
            t = st + 1;
            star = Some((sp, st + 1));
        } else {
            return false;
        }
    }
    pattern[p..].iter().all(|&c| c == b'*')
}

/// The edit distance of `a` and `b`, ignoring ASCII letter case.
pub(crate) fn distance(a: &[u8], b: &[u8]) -> usize {
    let mut row: Vec<usize> = (0..=b.len()).collect();
    for (i, ca) in a.iter().enumerate() {
        let mut diag = row[0];
        row[0] = i + 1;
        for (j, cb) in b.iter().enumerate() {
            let next = if ca.eq_ignore_ascii_case(cb) {
                diag
            } else {
                1 + diag.min(row[j]).min(row[j + 1])
            };
            diag = row[j + 1];
            row[j + 1] = next;
        }
    }
    row[b.len()]
}

/// The names among `names` (a key to compare, the name to show) that are
/// close to `wanted`, closest first (at most 5).
pub(crate) fn suggest<'a>(
    wanted: &str,
    names: impl Iterator<Item = (&'a str, String)>,
) -> Vec<String> {
    let wanted = wanted.trim();
    let w = wanted.as_bytes();
    let limit = (w.len() / 3).max(1);
    let lower = wanted.to_ascii_lowercase();
    // a name that holds the wanted text comes after the close names
    let holds = |key: &str| holds_wanted(w, &lower, key);
    let mut close: Vec<(usize, String)> = names
        .filter_map(|(key, shown)| {
            let near = key.len().abs_diff(w.len()) <= limit;
            match near.then(|| distance(w, key.as_bytes())) {
                Some(d) if d <= limit => Some((d, shown)),
                _ if holds(key) => Some((limit + 1, shown)),
                _ => None,
            }
        })
        .collect();
    close.sort();
    close.dedup_by(|a, b| a.1 == b.1);
    close.into_iter().take(5).map(|(_, s)| s).collect()
}

/// `key` holds `lower` (the wanted name `w`, lowercase), of 3 bytes or
/// more.
fn holds_wanted(w: &[u8], lower: &str, key: &str) -> bool {
    w.len() >= 3
        && key
            .as_bytes()
            .windows(lower.len())
            .any(|k| k.eq_ignore_ascii_case(lower.as_bytes()))
}

/// [`suggest`] can give `key` for `wanted`: it is close to it, or holds it.
pub(crate) fn near(wanted: &str, key: &str) -> bool {
    let wanted = wanted.trim();
    let w = wanted.as_bytes();
    let limit = (w.len() / 3).max(1);
    (key.len().abs_diff(w.len()) <= limit && distance(w, key.as_bytes()) <= limit)
        || holds_wanted(w, &wanted.to_ascii_lowercase(), key)
}

#[cfg(test)]
mod tests {
    use super::{distance, glob, suggest};

    #[test]
    fn glob_matches() {
        assert!(glob(b"in*", b"inv"));
        assert!(glob(b"*", b""));
        assert!(glob(b"?nv", b"Inv"));
        assert!(glob(b"*a*b", b"xaxxb"));
        assert!(!glob(b"n*", b"inv"));
        assert!(!glob(b"inv?", b"inv"));
        assert!(glob(b"IN*X", b"inv_x"));
    }

    #[test]
    fn edit_distance() {
        assert_eq!(distance(b"invv", b"inv"), 1);
        assert_eq!(distance(b"INV", b"inv"), 0);
        assert_eq!(distance(b"", b"abc"), 3);
        assert_eq!(distance(b"kitten", b"sitting"), 3);
    }

    #[test]
    fn suggestions_closest_first() {
        let names = ["inv", "nand2", "inv2", "buf"];
        let got = suggest("invv", names.iter().map(|&n| (n, n.to_owned())));
        assert_eq!(got, ["inv", "inv2"]);
        assert!(suggest("zzzzzz", names.iter().map(|&n| (n, n.to_owned()))).is_empty());
    }
}
