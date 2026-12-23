* rn_tran_keys: `step=` and `stop=` in `.tran`
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.tran step=1n stop=10n start=4n
.print tran v(b)
.end
