* ic_named_deep: `subckt=t` for a node that a body below sets by its port
.subckt s p
r1 p 0 1k
.ic v(p)=0.2
.ends
.subckt t q
r9 q m 1k
x9 m s
.ends
v1 a 0 1
x1 a t
.ic v(m)=0.4 subckt=t
.op
.end
