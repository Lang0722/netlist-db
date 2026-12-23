* tran_expression: an expression in quotes and one with no quotes
.param t=1n
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.tran t 't*3'
.print tran v(b)
.end
