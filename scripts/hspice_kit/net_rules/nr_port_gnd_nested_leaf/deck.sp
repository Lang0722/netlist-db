* nr_port_gnd_nested_leaf: nr_port_gnd_nested with the inner subckt named leaf
.subckt leaf b
r3 b 0 4k
r4 b gnd 8k
.ends
.subckt outer a gnd
r1 a gnd 1k
x2 a leaf
.ends
v1 p 0 3
v2 q 0 1
x1 p q outer
.op
.end
