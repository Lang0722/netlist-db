* ic_both: one node from the body and from the top level
.subckt s p
r1 p n 1k
r2 n 0 1k
c1 n 0 1n
.ic v(n)=0.1
.ends
v1 a 0 1
v2 b 0 1.2
x1 a s
x2 b s
.ic v(x1.n)=0.2
.tran 1n 2n
.op
.print tran v(x1.n) v(x2.n)
.end
