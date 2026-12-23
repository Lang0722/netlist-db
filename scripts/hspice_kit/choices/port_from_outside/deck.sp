* port_from_outside: is `x1.p` the node that the port `p` joins
.subckt s p q
r1 p q 1k
.ends
v1 a 0 1
x1 a 0 s
r2 x1.p 0 1k
r3 x1.p 0 1k
.op
.end
