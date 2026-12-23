* ic_named_in_body_value: a value of `subckt=s` in a body that reads a parameter of the body
.param w=0.1
.subckt s p
r1 p n 1k
r2 n 0 1k
.ends
.subckt t p w=0.2
x1 p s
.ic v(n)=w subckt=s
.ends
v1 a 0 1
x2 a t w=0.3
x3 a s
.op
.end
