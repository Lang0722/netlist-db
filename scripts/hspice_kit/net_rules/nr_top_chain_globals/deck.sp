* nr_top_chain_globals: a local name keeps the net of two .global names
.global g1 g2
.subckt s a
ra a 0 1k
r1 g1 0 1k
r2 g2 0 2k
r3 g1 g2 4k
.ends
v1 n 0 1
rt g1 0 4k
ru g2 0 8k
rb b 0 1k
x1 b s
v2 b g1x 1
rx g1x 0 1k
.connect n g1
.connect g1 g2
.op
.end
