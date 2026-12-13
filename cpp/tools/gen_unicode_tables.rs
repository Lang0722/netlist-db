// Prints the tables of src/text/unicode_tables.inc: the ranges of the
// characters from U+0080 for which a test of `char` is true.
//
//     rustc -O gen_unicode_tables.rs && ./gen_unicode_tables
fn ranges(name: &str, test: fn(char) -> bool) {
    let mut out: Vec<(u32, u32)> = Vec::new();
    let mut open: Option<u32> = None;
    for cp in 0x80..=0x10FFFFu32 {
        let yes = char::from_u32(cp).is_some_and(test);
        match (yes, open) {
            (true, None) => open = Some(cp),
            (false, Some(first)) => { out.push((first, cp - 1)); open = None; }
            _ => {}
        }
    }
    if let Some(first) = open { out.push((first, 0x10FFFF)); }
    println!("// {} ranges", out.len());
    println!("constexpr CodeRange {name}[] = {{");
    for chunk in out.chunks(4) {
        let row: Vec<String> = chunk.iter().map(|(a, b)| format!("{{0x{a:04X}, 0x{b:04X}}}")).collect();
        println!("    {},", row.join(", "));
    }
    println!("}};\n");
}
fn main() {
    ranges("kAlphabetic", char::is_alphabetic);
    ranges("kNumeric", char::is_numeric);
    ranges("kWhitespace", char::is_whitespace);
}
