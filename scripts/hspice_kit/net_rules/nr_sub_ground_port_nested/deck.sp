* nr_sub_ground_port_nested: .connect of ground and a port, with an instance below
.subckt t b
r3 b 0 4k
.ends
.subckt s p
.connect 0 p
r1 p x 1k
r2 x 0 2k
x2 x t
.ends
v1 a 0 2
x1 a s
.op
.end
