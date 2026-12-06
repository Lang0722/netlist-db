# Probes: conditional values without quotes

The parser reads a conditional expression without quotes after the `=` of
`key=value` (`.param x=a>b?1k:2k`): the rule is in the module doc of
`src/parser/tokens/values.rs`. The decks here asked HSPICE P-2019.06 about
it, one question per deck, and each folder holds its `hspice.lis`.
`golden/NOTES.md`, "Findings" ("Numbers, units and operators" and
"Comments, quotes and continuation lines"), says what each listing shows.
The forms that no deck asked about are in "Choices not probed".

They are not golden cases: they have no `expected.json`, and the tests do
not read them. A folder can move to `golden/cases/` with its listing and
its expected answers (`golden/NOTES.md`, "The golden cases and how to
regenerate them").

## How to run them

Each folder holds one `deck.sp`, in the style of `golden/cases/*/deck.sp`:
a title line, `.param a=1 b=2` (and more), the lines under test, one
resistor per parameter with the parameter as its value, a source and
`.op`. The resistor values of the listing tell what HSPICE read. A deck
that HSPICE rejects tells it by its error. HSPICE stops at the first error
of a deck, so the lines after it were not checked: the `ut2_*` and `ut3_*`
decks ask such lines alone. On the machine that reaches the VM:

```
golden/tools/run_hspice.sh scripts/hspice_kit/unquoted_ternary/ut_nospace
```

writes `hspice.lis` into the folder (one folder per run).

## The decks

`a=1`, `b=2` unless the deck says otherwise, and values are in ohms. "Error" in
the netlist-db column is the Error `trailing_text` ("text after the end of
the statement"): the statement is skipped, and it gives no value.

| Deck | Question | HSPICE P-2019.06 | netlist-db |
|---|---|---|---|
| `ut_nospace` | No spaces: `x=a>b?1k:2k`, `y=a<b?3k:4k`, and `q='a>b?5k:6k'` in quotes | rx=2k, ry=3k, rq=6k | the same |
| `ut_space_qc` | Spaces around `?` and `:` only (`x=a>b ? 1k : 2k`, then `a<b? 3k :4k`, `a<b ?5k: 6k`) | syntax error at `?` (line 3) | Error on each line |
| `ut_space_all` | Spaces around the comparison too (`x = a > b ? 1k : 2k`, then `a < b?3k:4k`, `a<b ? 5k : 6k`) | syntax error at `>` (line 3) | Error on each line |
| `ut_compare_ops` | Each comparison without spaces: `<`, `>`, `<=`, `>=`, `==`, `!=` | rlt=1k, rgt=2k, rle=3k, rge=4k, req=6k, rne=5k | the same |
| `ut_logic_ops` | `&&`, `\|\|`, `!` without spaces, and `ns = a < b && ! z0 ? 7k : 8k` | syntax error at `<` of the `ns` line (line 6) | ran=1k, ro=3k, rn=5k, Error on the `ns` line |
| `ut_nested` | Nested conditionals, in the `:` part and in the `?` part, with and without spaces (`c=3`, `d=4`) | syntax error at `>` of `z = a > b ? ...` (line 5), and `ut2_nested_nospace` asks line 4 | rx=2k, Error on the `y` line and the `z` line |
| `ut_paren_cond` | A condition in parentheses (`(a>b)?1k:2k`, `y = (a < b) ? 3k : 4k`), a call in a part | syntax error at `?` of the `y` line (line 4) | rx=2k, rz=5k, Error on the `y` line |
| `ut_then_key` | A `key=value` after the conditional (`x=a<b?1k:2k y=3k`, `z = a < b ? 4k : 5k w=6k`) | syntax error at `<` of the `z` line (line 4) | rx=1k, ry=3k, Error on the `z` line (no `z`, no `w`) |
| `ut_arith_space` | Arithmetic with spaces in a part (`c=3k`, `d=4k`): `x = a < b ? c * 2 : d`, `y = a > b ? c : d * 2`, `z = a < b ? (c * 3) : d` | syntax error at `<` (line 3) | Error on each line |
| `ut_plus_line` | A conditional that goes on on a `+` line (`x = a < b ?` / `+ 1k : 2k`, and `y=a<b?3k` / `+ :4k`) | syntax error at `<` (line 3) | Error on both lines |
| `ut_subckt_x` | A `.subckt` default and `X`-line values, with and without spaces | syntax error at `<` of `.subckt cell2 ... k = a < b ? 3k : 4k` (line 6) | x1.rc=2k, x2.rc=5k, Error on the `.subckt cell2` line and the `x3` line, and `x4` calls the skipped `cell2` (Error `unresolved_subckt`) |
| `ut_eq_sep` | `==` against the `=` of `key=value` (`a=b=1`: `x=a==b?1k:2k`, `y = a == b ? 3k : 4k`), and `z = c >= d` (`c=3`, `d=1`) | syntax error at `=` `=` of the `y` line (line 4) | rx=1k, Error on the `y` line and the `z` line |
| `ut2_logic_nospace` | The lines of `ut_logic_ops` with no space, alone | ran=1k, ro=3k, rn=5k | the same |
| `ut2_paren_nospace` | The lines of `ut_paren_cond` with no space, alone | rx=2k, rz=5k | the same |
| `ut2_nested_else` | `x=a>b?1k:c<d?2k:3k` (`c=3`, `d=4`) | rx=2k | the same |
| `ut2_nested_nospace` | `x=a>b?1k:c<d?2k:3k`, then `y=a<b?c>d?4k:5k:6k` | Undefined parameter "a<b" for y (line 4) | rx=2k, Error on the `y` line |
| `ut2_nested_then_paren` | `y=a<b?(c>d?4k:5k):6k` | ry=5k | the same |
| `ut2_then_key_nospace` | `x=a<b?1k:2k y=3k` | rx=1k, ry=3k | the same |
| `ut2_subckt_nospace` | A `.subckt` default `k=a>b?1k:2k` and an `X`-line value `k=a<b?5k:6k` | x1.rc=2k, x2.rc=5k | the same |
| `ut2_eq_nospace` | `x=a==b?1k:2k` with `a=b=1` | rx=1k | the same |
| `ut2_space_around_eq` | Spaces around the `=` of `key=value` only: `.param x = a<b?1k:2k` | rx=1k | the same |
| `ut2_ge_space` | `z = c >= d` with no `?` (`c=3`, `d=1`) | syntax error at `>` `=` | Error |
| `ut2_r_key` | `rx 1 0 r=a<b?1k:2k` | Undefined parameter "a<b?1k:2k" for rx | Error |
| `ut2_m_names_paren` | `M1 d g 0 0 n l=1u w=(k>j)?j:k` (`k=2u`, `j=3u`) | Undefined parameter "k>j" for m1 | Error |
| `ut3_le_space` | `z = c <= d` (`c=3`, `d=1`) | syntax error at `<` `=` | Error |
| `ut3_ne_space` | `z = c != d` | z=3 (rz=4k), no warning | the same (` != d` is a parameter `!`) |
| `ut3_and_space` | `z = c && d` | syntax error at `&&` | Error |
| `ut3_or_space` | `z = c \|\| d` | syntax error at `\|\|` | Error |
| `ut3_not_space` | `z = c ! d` | syntax error at `!` | Error |
| `ut3_colon_space` | `z = c : d` | syntax error at `:` | Error |
| `ut3_x_space` | `x3 1 0 cell k = a > b ? 7k : 8k` | syntax error at `>` | Error |
| `ut3_then_compare` | `y=a<b?c>d:6` (`c=4`, `d=3`): a comparison in the `?` part, with no nested `?` | Undefined parameter "a<b" for y | Error |
| `ut3_then_nested_q` | `y=a<b?c?4k:5k:6k` (`c=1`): a conditional with no comparison in the `?` part | ry=4k | the same |
| `ut3_r_number` | `rx 1 0 r=2k<3k?4k:5k`, `ry 1 0 r=6k>1k` | rx=2k, ry=6k | the same |
| `f24_hx_53` | `M1 d g 0 0 n l=1u w=2<3` (round f24, `scripts/hspice_kit/rounds/forms24.py`) | `w eff` 2.0000 | w=2 |
| `f24_hx_54` | `w=2>3` | `w eff` 2.0000 | w=2 |
| `f24_hx_59` | `w=2?3:4` | `w eff` 2.0000 | w=2 |
| `f24_hx_60` | `w=k?j:1` (`k=2u`, `j=3u`) | Undefined parameter "k?j:1" for m1 | Error |
