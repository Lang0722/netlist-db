* nr_port_gnd_nested_pass: a port named gnd whose net goes to the port of an instance below
.subckt leaf b c
r3 b c 4k
r4 c 0 8k
.ends
.subckt outer a gnd
r1 a gnd 1k
x2 a gnd leaf
x3 a 0 leaf
.ends
v1 p 0 3
v2 q 0 1
x1 p q outer
.op
.end
