* ic_siblings: two instances that set the node of their ports
.subckt s p w=0.1
r1 p 0 1k
.ic v(p)=w
.ends
v1 a 0 1
r9 a b 1k
x1 b s w=0.2
x2 b s w=0.3
.op
.end
