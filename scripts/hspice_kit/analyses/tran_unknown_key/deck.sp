* tran_unknown_key: an unknown key with a number, `foo=3`
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.tran 1n 10n foo=3
.print tran v(b)
.end
