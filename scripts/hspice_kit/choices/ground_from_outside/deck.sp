* ground_from_outside: `x1.0` and `x1.gnd` with no such port
.subckt s p
r1 p 0 1k
.ends
v1 a 0 1
x1 a s
r2 a x1.0 1k
r3 a x1.gnd 1k
.op
.end
