* rn_tran_parens: a `sweep` of `.tran` in parentheses
.param k=1
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 'k*1k'
c1 b 0 1p
.tran 1n 10n (sweep k 1 2 1)
.print tran v(b)
.end
