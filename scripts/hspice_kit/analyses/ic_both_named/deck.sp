* ic_both_named: one node from the body and from `subckt=`
.ic v(n)=0.2 subckt=s
.subckt s p
r1 p n 1k
r2 n 0 1k
c1 n 0 1n
.ic v(n)=0.1
.ends
v1 a 0 1
x1 a s
.tran 1n 2n
.op
.print tran v(x1.n)
.end
