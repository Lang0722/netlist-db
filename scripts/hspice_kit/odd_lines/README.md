# Probes: a `.lib` line with no words, a lone `.endl`, and a `+` line that starts with `=`

Five forms that a deck can hold by mistake. The decks here asked HSPICE
P-2019.06 about them on 2026-12-22, one question per deck, and each folder
holds its `hspice.lis`. The three `ol2_*` decks are controls: the lines of
the two `+ =5` decks on one line, and a `.lib` line with only a comment.
`golden/NOTES.md`, "Findings" ("Includes and libraries" and "Comments,
quotes and continuation lines"), says what each listing shows.

They are not golden cases: they have no `expected.json`.
`tests/query_odd_lines_test.cc` checks what netlist-db reads. Each folder
holds one `deck.sp`, in the style of `golden/cases/*/deck.sp`: a title
line, the lines under test, one resistor per parameter with the parameter
as its value, a source and `.op`. `golden/tools/run_hspice.sh <folder>`
runs one (`golden/NOTES.md`, "The golden cases and how to regenerate
them").

## The decks

| Deck | Form | netlist-db reads | HSPICE |
|---|---|---|---|
| `ol_lib_bare` | `.lib` alone, between two `.param` lines, no `.endl` in the deck | the Error `syntax_error` for the `.lib` line; rb=2k, rc=3k | stops: `.lib should have a filename with correct section` |
| `ol_lib_bare_endl` | `.lib` alone, then `.param c=3k`, then `.endl` | the same Error; rb=2k, rc=3k; the Warning `unknown_command` for the `.endl` line | stops with the same error |
| `ol2_lib_comment_endl` | `.lib $ a comment`, then `.param c=3k`, then `.endl` | the Error `trailing_text` for the `.lib` line; rb=2k, rc=3k | stops with the same error |
| `ol_endl_alone` | `.endl` alone, between two `.param` lines, no `.lib` in the deck | the Warning `unknown_command` for the `.endl` line; rb=2k, rc=3k | ignores the line and says nothing; rb=2k, rc=3k |
| `ol_plus_eq` | `rb 1 0 b`, then the line `+ =5` | the parameter `b=5` of `rb`, which has no value; rc=3k | the same: it warns that the parameter `b` is not supported and ignored, and drops `rb` as a "recovered resistor"; rc=3k |
| `ol2_r_eq` | `rb 1 0 b =5` | the same as `ol_plus_eq` | the same as `ol_plus_eq` |
| `ol_x_plus_eq` | `x1 1 0 s` (a subckt `s` is defined), then the line `+ =5` | the parameter `s=5` of `x1`, whose subckt name is then `0`: the Error `unresolved_subckt`; rc=3k | stops: `syntax error at or before "s" "5"` |
| `ol2_x_eq` | `x1 1 0 s =5` | the same as `ol_x_plus_eq` | stops with the same error |

## What changed after the run

- A `.lib` line with no words does not start a section. Before, the parser
  skipped the lines up to an `.endl` with no diagnostic for the `.lib`
  line (`ol_lib_bare_endl`).
- The message for a lone `.endl` said that HSPICE ignores it with a
  warning. HSPICE gives none.
- `ol_plus_eq` was the Error `trailing_text`, and `rb` was skipped.
