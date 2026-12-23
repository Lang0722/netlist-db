* out_graph_syntax: .graph tran v(a)+v(b), a syntax error
v1 a 0 pwl(0 0 10n 1)
r1 a b 1k
r2 b 0 1k
.tran 1n 10n
.graph tran v(a)+v(b)
.print tran v(a)
.end
