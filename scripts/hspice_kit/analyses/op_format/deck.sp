* op_format: `.op all 1n`
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.op all 1n
.tran 1n 3n
.print tran v(b)
.end
