# Probes: where the two expression engines differ

The query tool evaluates expressions with `expr/` (crate `netlist-expr`),
and the model selector with `src/eval/`. The module doc of `src/eval.rs`,
"The other engine", lists the inputs where the two give different results.
These decks ask HSPICE P-2019.06-SP1-1 which result is right: one deck for
each difference, so that a deck that HSPICE rejects does not hide the
others.

Each deck sets `.param z=0`, then for each expression `pN` a source
`vN nN 0 'pN'` and a resistor on `nN`. The `.op` voltage of `nN` is the
value of `pN`. The decks ran on 2026-12-06 and their listings are next to
them (`hspice.lis`, with no `lic:` lines).

| Deck | Expression | HSPICE |
|---|---|---|
| `eng_div_zero` | `1/z` | 1e28 |
| `eng_zero_div_zero` | `z/z` | 0 |
| `eng_tiny_true` | `1e-30 ? 1 : 2`, `1e-27 ? 1 : 2`, `1e-30 \|\| z` | 2, 1, 0 |
| `eng_lt_tol` | `1 < 1+1e-14 ? 1 : 2`, `1+1e-14 > 1 ? 1 : 2`, `1 == 1+1e-14 ? 1 : 2` | 2, 2, 1 |
| `eng_exp_large` | `exp(100)/1e40`, `cosh(100)/1e40` | 5.5406u, 2.7703u (`exp(80)`, `cosh(80)`) |
| `eng_exp_huge` | `exp(1000)` | 5.540e34 (`exp(80)`) |
| `eng_log_zero` | `log(z)` | -64.4724 (`log(1e-28)`) |
| `eng_db_zero` | `db(z)` | -560 |
| `eng_asin_range` | `asin(2)` | 0, with the warning `Reset value of asin(  2.00) to zero` |
| `eng_acos_range` | `acos(-2)` | 0, with the same warning for `acos` |
| `eng_pow_zero_neg` | `pow(z,-1)` | 0 |
| `eng_pow_zero` | `pow(z,0)`, `pow(z,2)`, `pwr(z,0)` | 0, 0, 0 |
| `eng_max_three` | `max(1,2,3)`, `min(3,1,2)` | REJECTED: `Too many arguments in function call` |
| `eng_max_one` | `max(5)` | REJECTED: `Too few arguments in function call` |
