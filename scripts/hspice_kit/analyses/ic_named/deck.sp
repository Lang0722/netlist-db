* ic_named: `subckt=`: every instance, with a parameter that only the instance has, and not the node `n` of the top level
.subckt s p w=1
r1 p n 1k
r2 n 0 1k
c1 n 0 1n
.ends
v1 a 0 1
r1 a n 1k
r2 n 0 1k
c1 n 0 1n
x1 a s
x2 a s w=3
.ic v(n)='w*0.1' subckt=s
.tran 1n 2n
.op
.print tran v(n) v(x1.n) v(x2.n)
.end
