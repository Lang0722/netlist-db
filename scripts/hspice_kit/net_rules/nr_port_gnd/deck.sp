* nr_port_gnd: a port named gnd, on a node of the X line that is not ground
.subckt s a gnd
r1 a gnd 1k
r2 gnd 0 2k
r3 a gnd! 4k
.ends
v1 p 0 3
v2 q 0 1
x1 p q s
.op
.end
