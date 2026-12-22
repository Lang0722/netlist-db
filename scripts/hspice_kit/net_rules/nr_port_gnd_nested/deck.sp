* nr_port_gnd_nested: an instance inside an instance whose port is named gnd
.subckt t b
r3 b 0 4k
r4 b gnd 8k
.ends
.subckt s a gnd
r1 a gnd 1k
x2 a t
x3 gnd t
.ends
v1 p 0 3
v2 q 0 1
x1 p q s
.op
.end
