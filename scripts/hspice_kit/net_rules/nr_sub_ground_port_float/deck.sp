* nr_sub_ground_port_float: as nr_sub_ground_port, the node of the X line behind a resistor
.subckt s p
.connect 0 p
r1 p x 1k
r2 x 0 2k
v3 x 0 1
.ends
v1 b 0 2
ra b a 1k
x1 a s
.op
.end
