* ic_siblings_deep: two instances that set the node of their ports, the first one level deeper
.subckt s p w=0.1
r1 p 0 1k
.ic v(p)=w
.ends
.subckt t p
x3 p s w=0.2
.ends
v1 a 0 1
r9 a b 1k
x1 b t
x2 b s w=0.3
.op
.end
