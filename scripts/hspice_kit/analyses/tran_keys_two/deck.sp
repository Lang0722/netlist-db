* tran_keys_two: two keys: the start and a number that is ignored
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.tran 1n 10n foo=4n bar=0.5n
.print tran v(b)
.end
