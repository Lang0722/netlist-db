* nr_top_two_globals: a top-level .connect of two .global names, used in a subckt
.global g1 g2
.subckt s a
ra a 0 1k
r1 g1 0 1k
r2 g2 0 2k
.ends
v1 g1 0 1
rt g2 0 4k
rb b 0 1k
x1 b s
.connect g1 g2
.op
.end
