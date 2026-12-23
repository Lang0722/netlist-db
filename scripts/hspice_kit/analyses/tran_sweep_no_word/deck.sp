* tran_sweep_no_word: a sweep with no word `sweep`
.param k=1
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 'k*1k'
c1 b 0 1p
.tran 1n 3n k 1 2 1
.print tran v(b)
.end
