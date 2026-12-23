* ic_body: `.ic` in a body, with a parameter of the instance and for a port
.subckt s p q w=1
r1 p n 1k
r2 n q 1k
c1 n 0 1n
c2 q 0 1n
.ic v(n)='w*0.1' v(q)=0.2
.ends
v1 a 0 1
x1 a b s
x2 a c s w=3
r3 b 0 1k
r4 c 0 1k
.tran 1n 2n
.op
.print tran v(x1.n) v(x2.n) v(b) v(c)
.end
