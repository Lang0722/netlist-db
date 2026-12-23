* ic_path_named: one node by its path and by `subckt=`
.subckt s p
r1 p n 1k
r2 n 0 1k
c1 n 0 1n
.ends
v1 a 0 1
v2 b 0 1.2
x1 a s
x2 b s
.ic v(n)=0.1 subckt=s
.ic v(x1.n)=0.2
.tran 1n 2n
.op
.print tran v(x1.n) v(x2.n)
.end
