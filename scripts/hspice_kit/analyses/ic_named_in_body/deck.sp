* ic_named_in_body: `subckt=s` in a body: the instances of `s` in it, or all
.subckt s p
r1 p n 1k
r2 n 0 1k
.ends
.subckt t p
x1 p s
.ic v(n)=0.3 subckt=s
.ends
v1 a 0 1
x2 a t
x3 a s
.op
.end
