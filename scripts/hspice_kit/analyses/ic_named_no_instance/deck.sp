* ic_named_no_instance: `subckt=t` for a subckt with no instance
.subckt s p
r1 p n 1k
r2 n 0 1k
.ends
.subckt t p
r1 p n 1k
r2 n 0 1k
.ends
v1 a 0 1
x1 a s
.ic v(n)=0.4 subckt=t
.op
.end
