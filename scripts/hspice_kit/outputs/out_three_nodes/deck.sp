* out_three_nodes: v(a,b,c)
v1 a 0 1
r1 a b 1k
r2 b c 1k
r3 c 0 1k
.tran 1n 2n
.print tran v(a,b,c) v(b)
.end
