* tran_keys_around_start: a key before `start=` and one after it
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.tran 1n 4n foo=2n start=2n bar=10n
.print tran v(b)
.end
