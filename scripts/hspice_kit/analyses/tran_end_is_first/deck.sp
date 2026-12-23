* tran_end_is_first: a fifth number that is the first stop
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.tran 1n 4n 2n 10n 4n
.print tran v(b)
.end
