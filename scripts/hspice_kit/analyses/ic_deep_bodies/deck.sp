* ic_deep_bodies: the line of a body for a node of an instance in it, and the line of that body
.subckt s p
r1 p n 1k
r2 n 0 1k
.ic v(n)=0.2
.ends
.subckt t p
x9 p s
.ic v(x9.n)=0.4
.ends
v1 a 0 1
x1 a t
.op
.end
