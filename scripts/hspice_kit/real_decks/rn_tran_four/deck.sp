* rn_tran_four: `.tran` with four numbers: step, stop, start and the largest step
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.tran 1n 10n 4n 0.5n
.print tran v(b)
.end
