* nr_sub_ground_port: .connect of ground and a port, ground first
.subckt s p
.connect 0 p
r1 p x 1k
r2 x 0 2k
.ends
v1 a 0 2
x1 a s
.op
.end
