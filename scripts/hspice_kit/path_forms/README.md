# Probes: `$name` and `~` in the path of an include, and `;`

The parser reads the path of an `.include` or `.lib` line as written: a
`$name` in it is not replaced by the value of an environment variable, and
a `~` is not the home folder (`src/parser/include/mod.rs`, `include_path`).
A file that is not found under the literal path is the Error
`file_unreadable`, and its statements are missing. Decks that name their
model library through a variable (`.lib '$PDK_DIR/models.lib' tt`) are
common, so the question has weight. HSPICE was not asked about these
forms. `golden/NOTES.md`, "Choices not probed", states the choice; the
decks here ask HSPICE P-2019.06 about it, one question per deck. One more
deck asks about `;`, which some other simulators read as the start of a
comment.

They are not golden cases: they have no `hspice.lis` and no
`expected.json`, and the tests do not read them. Once a deck has run, its
folder can move to `golden/cases/` with its listing and its expected
answers (`golden/NOTES.md`, "The golden cases and how to regenerate them"),
and the NOTES bullet of the choice moves to the findings.

## How to run them

Each folder holds one `deck.sp`, in the style of `golden/cases/*/deck.sp`.
`pf_dollar_dir` and `pf_dollar_lib` also hold a folder whose name is the
six characters `$pf_dir`, with the included file in it: copy the folder
whole. No deck needs a variable to be set: the decks that name a file that
is not there ask for the error text of the listing, which shows the path
that HSPICE tried to open. On the machine that reaches the VM:

```
golden/tools/run_hspice.sh scripts/hspice_kit/path_forms/pf_dollar_dir
```

writes `hspice.lis` into the folder (one folder per run). Compare the
`.op` value of `rb`, and the warnings and errors of the listing, with the
column "netlist-db reads" below.

## The decks

| Deck | Question | netlist-db reads |
|---|---|---|
| `pf_dollar_dir` | `.include '$pf_dir/pf_inc.inc'` with no variable `pf_dir` and a folder named `$pf_dir` next to the deck: does HSPICE open the literal path (rb=2k), or does it replace `$pf_dir` (by nothing, or stop)? | the literal path: rb=2k, no diagnostic |
| `pf_dollar_lib` | The same for `.lib '$pf_dir/pf.lib' tt` | the literal path: rb=2k, no diagnostic |
| `pf_env_unset` | `.include '$pf_unset_var/pf_inc.inc'` with no such variable and no such folder: which path does the error of the listing name? | the Error `file_unreadable` for the literal path; rb=2k |
| `pf_installdir` | `.include '$installdir/pf_not_there.inc'`: HSPICE defines `installdir` itself. Does the error of the listing name the path with the install folder in it (then `$name` is replaced), or the literal text? | the Error `file_unreadable` for the literal path; rb=2k |
| `pf_tilde` | `.include '~/pf_not_there.inc'`: does the error name the home folder, or the literal `~`? | the Error `file_unreadable` for the literal path; rb=2k |
| `pf_semicolon` | `rb 1 0 b ; a note`, and a line that starts with `;`: are they comments (rb=2k, rc=3k), or does HSPICE stop? | two Errors (`trailing_text` for the `rb` line, `syntax_error` for the `;` line): `rb` is skipped; rc=3k |

If `pf_installdir` shows that HSPICE replaces `$name`, run one more deck
with a variable of the shell set to the folder of an included file (the
run script has to set it on the VM), to see the form of the name
(`$name`, `${name}`, `$(name)`) and where the name ends.
