* ic_port_path: a port by its path, `v(x1.q)`, where the node is `b`
.subckt s p q
r1 p q 1k
.ends
v1 a 0 1
x1 a b s
r2 b 0 1k
c1 b 0 1n
.ic v(x1.q)=0.1
.tran 1n 2n
.op
.print tran v(b)
.end
