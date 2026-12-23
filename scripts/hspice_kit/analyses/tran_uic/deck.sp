* tran_uic: `uic` with an `.ic`
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.ic v(b)=0.5
.tran 1n 3n uic
.print tran v(b)
.end
