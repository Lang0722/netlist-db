* nr_top_ground_global: a top-level .connect of ground and a .global name
.global g1
.subckt s a
r1 a g1 1k
.ends
v1 b 0 1
rt g1 b 4k
x1 b s
.connect 0 g1
.op
.end
