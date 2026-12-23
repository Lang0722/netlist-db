* port_gnd_from_outside: `x1.gnd` with a port `gnd`
.subckt s p gnd
r1 p gnd 1k
.ends
v1 a 0 3
v2 m 0 1
x1 a m s
r2 x1.gnd 0 1k
r3 x1.0 0 1k
.op
.end
