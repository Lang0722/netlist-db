* ic_named_two: `subckt=` after two voltages: does it count for both
.subckt s p
r1 p n 1k
r2 n k 1k
r3 k 0 1k
c1 n 0 1n
c2 k 0 1n
.ends
v1 a 0 1
x1 a s
.ic v(n)=0.1 v(k)=0.2 subckt=s
.tran 1n 2n
.op
.print tran v(x1.n) v(x1.k)
.end
