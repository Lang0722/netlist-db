* nr_port_0: a port named 0, on a node of the X line that is not ground
.subckt s a 0
r1 a 0 1k
r2 a gnd 2k
.ends
v1 p 0 3
v2 q 0 1
x1 p q s
.op
.end
