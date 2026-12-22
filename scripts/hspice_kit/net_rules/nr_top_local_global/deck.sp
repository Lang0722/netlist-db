* nr_top_local_global: a top-level .connect whose kept name is no .global name
.global g1
.subckt s a
ra a 0 1k
r1 g1 0 1k
.ends
v1 n 0 1
rt g1 0 4k
rb b 0 1k
x1 b s
.connect n g1
.op
.end
