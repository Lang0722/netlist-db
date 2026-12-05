//! The parsers of the dot commands that become records: the text after the
//! command name of `.model`, `.data`, `.ic`, `.nodeset` and `.connect`.
use nom::{
    IResult, Input as _, Parser,
    branch::alt,
    character::char,
    combinator::{map, map_res, opt},
    error::ErrorKind,
    multi::{many0, many1},
    sequence::preceded,
};

use super::command_names::canonical_cmd;
use super::lines::statement_end;
use super::tokens::{
    equal, float_unit, integer, item_sep, key, key_str, key_value, loss_sep, multiline_sep, name,
    name_str, node_sep, path, trailing_delims, v, value,
};
use crate::{
    ast::{
        ConnectBuilder, DataBuilder, DataFileBuilder, DataFilesBuilder, DataValuesBuilder,
        ModelBuilder, PnameColNumBuilder, ValueBuilder,
    },
    err::{ConnectFound, Failure, ParseErrorInner},
    span::{LocatedSpan, Span},
};

/// ``` spice
/// .MODEL mname ModelType ([level=val]
/// + [keyword1=val1][keyword2=val2]
/// + [keyword3=val3][LOT distribution value]
/// + [DEV distribution value]...)
/// ```
/// The parameters are optional: `.model rmod r` (golden `res_model`).
#[inline]
pub(super) fn model(i: LocatedSpan) -> IResult<LocatedSpan, ModelBuilder> {
    map(
        (
            // binned model names have dots: `nch.1`
            multiline_sep(name),
            multiline_sep(key_str),
            // the parameters may be in parentheses and separated by commas
            // (HSPICE delimiters); there may be none (`.model dmod d`)
            many0(preceded(node_sep, key_value)),
            opt(trailing_delims),
        ),
        |(name, model_type_ctx, params, _)| ModelBuilder {
            name,
            model_type: model_type_ctx.into(),
            params,
        },
    )
    .parse_complete(i)
}

/// Between the items of a `.data` block that ends with `.enddata`: white
/// space, comments and line breaks. Its rows do not need a leading `+`
/// (HSPICE reads them up to `.enddata`). (In a block with no `.enddata`, only
/// `+` continuation lines belong to it: see [`item_sep`].)
fn enddata_sep(i: LocatedSpan) -> IResult<LocatedSpan, ()> {
    let s: &str = i.fragment();
    let mut idx = 0;
    let mut line_start = false;
    while let Some(c) = s[idx..].chars().next() {
        match c {
            ' ' | '\t' | '\r' => idx += 1,
            '\n' => {
                idx += 1;
                line_start = true;
            }
            '+' if line_start => {
                idx += 1;
                line_start = false;
            }
            '*' | '$' => idx += s[idx..].find('\n').unwrap_or(s.len() - idx),
            _ => break,
        }
    }
    if idx == 0 {
        Err(nom::Err::Error(nom::error::Error::new(i, ErrorKind::Space)))
    } else {
        Ok((i.take_from(idx), ()))
    }
}

/// A separator of a `.data` block
type DataSep = for<'a> fn(LocatedSpan<'a>) -> IResult<LocatedSpan<'a>, ()>;

/// Whether `.enddata` closes the `.data` block that `text` follows: whether
/// the first line that is a `.data` or an `.enddata` (after spaces, tabs and
/// `+`, in any ASCII letter case) is the `.enddata`.
///
/// The forms of `.data` are `.da`, `.dat`, `.daa` and `.data` (`.daa` is not
/// a `.data` to [`canonical_cmd`]: `docs/KNOWN_ISSUES.md`, item 6), and those
/// of `.enddata` are `.endd`, `.endda`, `.enddat` and `.enddata`. As in
/// `match_lib`, a word ends where the characters of `tokens::is_key`
/// (`char::is_alphanumeric` and `_`) end, so `.data²` is not `.data`.
fn has_enddata(text: &str) -> bool {
    use super::tokens::is_key;
    const ENDDATA: [&str; 4] = ["endd", "endda", "enddat", "enddata"];
    const DATA: [&str; 4] = ["da", "dat", "daa", "data"];
    for line in text.split('\n') {
        let Some(t) = line.trim_start_matches([' ', '\t', '+']).strip_prefix('.') else {
            continue;
        };
        let word = &t[..t.find(|c| !is_key(c)).unwrap_or(t.len())];
        let is_one_of = |forms: &[&str]| forms.iter().any(|f| word.eq_ignore_ascii_case(f));
        if is_one_of(&ENDDATA) {
            return true;
        }
        if is_one_of(&DATA) {
            return false;
        }
    }
    false
}

#[inline]
fn enddata(i: LocatedSpan) -> IResult<LocatedSpan, ()> {
    map_res((char('.'), key_str), |(_, (key, _))| {
        if canonical_cmd(&key.to_ascii_lowercase()) == "enddata" {
            Ok(())
        } else {
            Err(())
        }
    })
    .parse_complete(i)
}

/// ``` spice
/// .DATA name pname1 pname2 ...
/// + val11 val12 ...
/// .ENDDATA
/// .DATA name MER|LAM
/// + FILE='file1' p1=1 p2=3 [OUT='out']
/// .ENDDATA
/// ```
/// The rows may also be written without `+`.
#[inline]
pub(super) fn data(i: LocatedSpan) -> IResult<LocatedSpan, DataBuilder> {
    let sep: DataSep = if has_enddata(i.fragment()) {
        enddata_sep
    } else {
        item_sep
    };
    // (the name is on the `.data` line)
    let (i, name) = preceded(item_sep, key).parse_complete(i)?;
    let (i, (first_str, first)) = preceded(sep, name_str).parse_complete(i)?;
    if first_str.starts_with('.') {
        // a command, not a parameter
        return Err(nom::Err::Error(nom::error::Error::new(i, ErrorKind::Tag)));
    }
    if first_str.eq_ignore_ascii_case("MER") || first_str.eq_ignore_ascii_case("LAM") {
        let (i, files) = data_files(i, sep)?;
        let values = if first_str.eq_ignore_ascii_case("MER") {
            DataValuesBuilder::MER(files)
        } else {
            DataValuesBuilder::LAM(files)
        };
        return Ok((i, DataBuilder { name, values }));
    }
    let (end, values) = inline_data(i, first, sep);
    Ok((end, DataBuilder { name, values }))
}

/// The `FILE=` items of a `.data MER` or `.data LAM` block, each with its
/// column numbers, and its `OUT=` item, up to `.enddata`
#[inline]
fn data_files(i: LocatedSpan, sep: DataSep) -> IResult<LocatedSpan, DataFilesBuilder> {
    let keyed = move |key: &'static str| {
        map_res(
            (preceded(sep, name_str), equal(path)),
            move |((k, _), path)| {
                if k.eq_ignore_ascii_case(key) {
                    Ok(path)
                } else {
                    Err(())
                }
            },
        )
    };
    let pname_col_num = map_res(
        (preceded(sep, name_str), equal(integer)),
        |((pname_str, pname), col_num)| {
            if pname_str.eq_ignore_ascii_case("FILE") || pname_str.eq_ignore_ascii_case("OUT") {
                Err(())
            } else {
                Ok(PnameColNumBuilder { pname, col_num })
            }
        },
    );
    map(
        (
            many1(map(
                (keyed("FILE"), many1(pname_col_num)),
                |(file, pname_col_num)| DataFileBuilder {
                    file,
                    pname_col_num,
                },
            )),
            opt(keyed("OUT")),
            sep,
            enddata,
        ),
        |(files, out, _, _)| DataFilesBuilder { files, out },
    )
    .parse_complete(i)
}

/// The rows of a `.data` block written in the netlist, at `i` after its first
/// parameter name `first`: the parameter names, up to the first number (or
/// `DATAFORM`, after which the values are expressions), then the values, up to
/// `.enddata`. Never fails.
fn inline_data(
    i: LocatedSpan<'_>,
    first: Span,
    sep: DataSep,
) -> (LocatedSpan<'_>, DataValuesBuilder) {
    // the parameter names, up to the first number (or `DATAFORM`)
    let mut params = vec![first];
    let mut end = i;
    let mut dataform = false;
    while let Ok((j, ())) = sep(end) {
        if j.fragment().starts_with('.') || float_unit(j).is_ok() {
            break;
        }
        let Ok((k, (param_str, param))) = name_str(j) else {
            break;
        };
        end = k;
        if param_str.eq_ignore_ascii_case("DATAFORM") {
            dataform = true;
            break;
        }
        params.push(param);
    }
    // the values, up to `.enddata`
    let mut nums = Vec::new();
    let mut exprs = Vec::new();
    while let Ok((j, ())) = sep(end) {
        if let Ok((k, ())) = enddata(j) {
            end = k;
            break;
        }
        if dataform {
            let Ok((k, v)) = value(j) else { break };
            exprs.push(v);
            end = k;
        } else {
            let Ok((k, v)) = float_unit(j) else { break };
            nums.push(v);
            end = k;
        }
    }
    let values = if dataform {
        DataValuesBuilder::InlineExpr {
            params,
            values: exprs,
        }
    } else {
        DataValuesBuilder::InlineNum {
            params,
            values: nums,
        }
    };
    (end, values)
}

#[inline]
fn subckt(i: LocatedSpan) -> IResult<LocatedSpan, Span> {
    map_res(
        (name_str, loss_sep, char('='), loss_sep, name),
        |((keyword, _), _, _, _, name)| {
            if keyword.to_lowercase().eq("subckt") {
                Ok(name)
            } else {
                Err("want subckt")
            }
        },
    )
    .parse_complete(i)
}

/// A node: `V(node)` or `node`, but not the `subckt=` keyword
#[inline]
fn node(i: LocatedSpan) -> IResult<LocatedSpan, Span> {
    alt((
        v,
        map_res(name_str, |(s, span)| {
            if s.eq_ignore_ascii_case("subckt") {
                Err(())
            } else {
                Ok(span)
            }
        }),
    ))
    .parse_complete(i)
}

/// `V(node)=val`, `node=val` or `node val`
#[inline]
fn node_volt(i: LocatedSpan) -> IResult<LocatedSpan, (Span, ValueBuilder)> {
    map(
        (node, loss_sep, opt(char('=')), loss_sep, value),
        |(node, _, _, _, val)| (node, val),
    )
    .parse_complete(i)
}

/// The node voltages of a `.ic` or a `.nodeset` line, each with the
/// `subckt=` name of the line. The two commands have the same syntax.
#[inline]
pub(super) fn node_volts(
    i: LocatedSpan,
) -> IResult<LocatedSpan, impl Iterator<Item = (Span, ValueBuilder, Option<Span>)>> {
    map(
        (many1(multiline_sep(node_volt)), opt(multiline_sep(subckt))),
        |(iter, opt_subckt)| {
            iter.into_iter()
                .map(move |(node, val)| (node, val, opt_subckt))
        },
    )
    .parse_complete(i)
}

/// ``` spice
/// .CONNECT node1 node2
/// ```
/// Exactly two node names (separated as the names of `.global`), and
/// nothing after them. Anything else fails with
/// [`ParseErrorInner::ConnectNodes`], which says what the line has
/// ([`ConnectFound`]), so the statement is skipped. Unlike its siblings,
/// it reads the end of the statement itself: what follows the names is
/// part of that error.
pub(super) fn connect(i: LocatedSpan<'_>) -> Result<(LocatedSpan<'_>, ConnectBuilder), Failure> {
    let (rest, names) = many0(preceded(node_sep, name)).parse_complete(i)?;
    let found = match (names.as_slice(), statement_end(rest)) {
        (&[node1, node2], Ok(next)) => return Ok((next, ConnectBuilder { node1, node2 })),
        (_, Ok(_)) => ConnectFound::Names(names.len()),
        (_, Err(_)) => ConnectFound::NotAName { after: names.len() },
    };
    Err(ParseErrorInner::ConnectNodes { found }.into())
}

#[test]
fn enddata_before_the_next_data() {
    // the first `.data` or `.enddata` line decides; short forms and any case
    assert!(has_enddata("1 2\n.enddata\n.data b"));
    assert!(has_enddata("1 2\r\n + .ENDD\r\n"));
    assert!(has_enddata(".endda"));
    assert!(has_enddata(" \t.enddat x"));
    assert!(!has_enddata("1 2\n.data b\n.enddata"));
    assert!(!has_enddata(".DAT\n.enddata"));
    assert!(!has_enddata(".da\n.enddata"));
    assert!(!has_enddata(".daa\n.enddata"));
    assert!(!has_enddata(""));
    assert!(!has_enddata("1 2\n3 4"));
    // not these: a longer word, a line that starts with another word
    assert!(has_enddata(".datas\n.enddata_x\n.endd1\n.enddata"));
    assert!(!has_enddata("x .enddata\n* .enddata\n..enddata"));
    assert!(has_enddata(".enddata$ comment"));
    // a word ends where `char::is_alphanumeric` and `_` end
    assert!(has_enddata(".data\u{b2}\n.enddata"));
}
