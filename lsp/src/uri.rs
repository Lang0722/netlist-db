//! `file:` URIs and the paths of files: the editor names a document by its
//! URI, the parser by its path.
use std::path::{Path, PathBuf};

/// The path of a `file:` URI; `None` for another scheme.
pub fn to_path(uri: &str) -> Option<PathBuf> {
    let rest = uri.strip_prefix("file://")?;
    // (the authority, usually empty, ends at the first `/`)
    let path = &rest[rest.find('/')?..];
    let decoded = percent_decode(path);
    // `/c:/dir` is `c:/dir` on Windows
    let b = decoded.as_bytes();
    let drive = b.len() > 2 && b[0] == b'/' && b[1].is_ascii_alphabetic() && b[2] == b':';
    Some(PathBuf::from(if drive { &decoded[1..] } else { &decoded }))
}

/// The `file:` URI of `path`
pub fn from_path(path: &Path) -> String {
    let text = path.to_string_lossy().replace('\\', "/");
    let mut uri = String::from("file://");
    if !text.starts_with('/') {
        uri.push('/');
    }
    for b in text.bytes() {
        if b.is_ascii_alphanumeric() || b"/-._~".contains(&b) {
            uri.push(b as char);
        } else {
            uri.push_str(&format!("%{b:02X}"));
        }
    }
    uri
}

fn percent_decode(s: &str) -> String {
    let b = s.as_bytes();
    let mut out = Vec::with_capacity(b.len());
    let mut k = 0;
    while k < b.len() {
        let hex = (b[k] == b'%')
            .then(|| b.get(k + 1..k + 3))
            .flatten()
            .and_then(|h| std::str::from_utf8(h).ok())
            .and_then(|h| u8::from_str_radix(h, 16).ok());
        match hex {
            Some(byte) => {
                out.push(byte);
                k += 3;
            }
            None => {
                out.push(b[k]);
                k += 1;
            }
        }
    }
    String::from_utf8_lossy(&out).into_owned()
}

/// `path` in the form that names a file once: its canonical form (links
/// followed), or `path` itself for a file that is not on the disk. The
/// server compares files by this form, and answers with the names that
/// the editor uses ([`normal`]).
pub fn canonical(path: &Path) -> PathBuf {
    std::fs::canonicalize(path).unwrap_or_else(|_| path.to_path_buf())
}

/// `path` without its `.` and `..` parts, by its text alone: links are not
/// followed, so a file under a linked folder keeps the name that the
/// editor has for it.
pub fn normal(path: &Path) -> PathBuf {
    use std::path::Component;
    let mut out = PathBuf::new();
    for part in path.components() {
        let last = out.components().next_back();
        match (part, last) {
            (Component::CurDir, _) => {}
            (Component::ParentDir, Some(Component::Normal(_))) => {
                out.pop();
            }
            // (the folder above the root is the root)
            (Component::ParentDir, Some(Component::RootDir)) => {}
            (other, _) => out.push(other),
        }
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_path_survives_the_uri() {
        for path in ["/a/b c/$d/é.sp", "/x.sp"] {
            let uri = from_path(Path::new(path));
            assert!(uri.starts_with("file:///"), "{uri}");
            assert!(!uri.contains(' '));
            assert_eq!(to_path(&uri), Some(PathBuf::from(path)));
        }
        assert_eq!(
            to_path("file:///c%3A/d/x.sp"),
            Some(PathBuf::from("c:/d/x.sp"))
        );
        assert_eq!(to_path("untitled:x"), None);
    }

    #[test]
    fn dots_are_removed_by_the_text() {
        for (path, normal_form) in [
            ("/a/b/../c/./d.sp", "/a/c/d.sp"),
            ("/a/../../b", "/b"),
            ("a/../../b", "../b"),
            ("/a/b", "/a/b"),
        ] {
            assert_eq!(
                normal(Path::new(path)),
                PathBuf::from(normal_form),
                "{path}"
            );
        }
    }
}
