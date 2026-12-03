# Probes: conditional expressions without quotes

The parser reads a conditional expression without quotes after the `=` of
`key=value` (`.param x=a>b?1k:2k`, `.param y = a > b ? 10k : 20k`): the
rule is in the module doc of `src/parser/tokens/values.rs`. HSPICE was not
asked about these forms. `golden/NOTES.md`, "Choices not probed", lists each
choice; the decks here ask HSPICE P-2019.06 about them, one question per deck.

They are not golden cases: they have no `hspice.lis` and no
`expected.json`, and the tests do not read them. Once a deck has run, its
folder can move to `golden/cases/` with its listing and its expected
answers (`golden/NOTES.md`, "The golden cases and how to regenerate them"),
and the NOTES bullet of the choice moves to the findings.

## How to run them

Each folder holds one `deck.sp`, in the style of `golden/cases/*/deck.sp`:
a title line, `.param a=1 b=2` (and more), the `.param` lines under test,
one resistor per parameter with the parameter as its value, a source and
`.op`. The resistor values of the listing tell what HSPICE read; a deck
that HSPICE rejects tells it by its error. On the machine that reaches the
VM:

```
golden/tools/run_hspice.sh scripts/hspice_kit/unquoted_ternary/ut_nospace
```

writes `hspice.lis` into the folder (one folder per run). Compare the
`.op` resistor values with the column "netlist-db reads" below, which is
what `resolve_element` gives for each resistor.

## The decks

`a=1`, `b=2` unless the deck says otherwise; a value in ohms.

| Deck | Question | netlist-db reads |
|---|---|---|
| `ut_nospace` | Is an unquoted conditional with no spaces read (`x=a>b?1k:2k`, `y=a<b?3k:4k`), as the quoted one (`q='a>b?5k:6k'`)? | rx=2k, ry=3k, rq=6k |
| `ut_space_qc` | Spaces around `?` and `:` only (`a>b ? 1k : 2k`, `a<b? 3k :4k`, `a<b ?5k: 6k`) | rx=2k, ry=3k, rz=5k |
| `ut_space_all` | Spaces around the comparison too (`x = a > b ? 1k : 2k`, `a < b?3k:4k`) | rx=2k, ry=3k, rz=5k |
| `ut_compare_ops` | Each comparison without spaces: `<`, `>`, `<=`, `>=`, `==`, `!=` | rlt=1k, rgt=2k, rle=3k, rge=4k, req=6k, rne=5k |
| `ut_logic_ops` | `&&`, `\|\|` and `!` (`!z0?5k:6k` with `z0=0`), and `a < b && ! z0 ? 7k : 8k` with spaces | ran=1k, ro=3k, rn=5k, rns=7k |
| `ut_nested` | Nested conditionals, in the `:` part and in the `?` part, with and without spaces (`c=3`, `d=4`) | rx=2k, ry=5k, rz=7k |
| `ut_paren_cond` | A condition in parentheses (`(a>b)?1k:2k`, `(a < b) ? 3k : 4k`), a call in a part (`max(5k,1k)`) | rx=2k, ry=3k, rz=5k |
| `ut_then_key` | A `key=value` after the conditional on the same line (`x=a<b?1k:2k y=3k`, `z = a < b ? 4k : 5k w=6k`) | rx=1k, ry=3k, rz=4k, rw=6k |
| `ut_arith_space` | Arithmetic with spaces in a part (`c=3k`, `d=4k`): `x = a < b ? c * 2 : d`; `y = a > b ? c : d * 2` (is ` * 2` a comment, as after `.param b = a * 2`, golden `unquoted_space_val`?); `z = a < b ? (c * 3) : d` | the line of `x` is an error ("text after the end of the statement"), so `rx` has no value; ry=4k (` * 2` is a comment); rz=9k |
| `ut_plus_line` | A conditional that goes on on a `+` line (`x = a < b ?` / `+ 1k : 2k`; `y=a<b?3k` / `+ :4k`) | both lines are errors ("text after the end of the statement"): no value |
| `ut_subckt_x` | A `.subckt` default (`k=a>b?1k:2k`, `k = a < b ? 3k : 4k`) and `X`-line values (`k=a<b?5k:6k`, `k = a > b ? 7k : 8k`) | x1.rc=2k, x2.rc=5k, x3.rc=8k, x4.rc=3k |
| `ut_eq_sep` | `==` against the `=` of `key=value` (`a=b=1`: `x=a==b?1k:2k`, `y = a == b ? 3k : 4k`), and `z = c >= d` with no `?` (`c=3`, `d=1`): the value `c`, or the comparison? | rx=1k, ry=3k, rz=3k (`z` is `c`, and `>` is a parameter with the value `d`, as before this rule) |

An `M` line was asked once, in round f24 (`scripts/hspice_kit/rounds/forms24.py`,
decks `hx_53`, `hx_54`, `hx_59`, `hx_60`: `w=2<3`, `w=2>3`, `w=2?3:4`,
`w=k?j:1`); see `golden/NOTES.md`, "Differences that stay: netlist-db gives
an error row". Its listings were not stored.
