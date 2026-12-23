* tran_pair_back: two pairs whose second stop is below the first, and whose second step is not
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.tran 1n 5n 6n 2n
.print tran v(b)
.end
