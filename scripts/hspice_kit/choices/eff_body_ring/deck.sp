* eff_body_ring: two body `.param`s that read each other, and that no line reads
.subckt cell a b w=2
.param z='y' y='z'
r1 a b 1k
.ends
v1 1 0 1
r0 1 0 1k
x1 1 0 cell
.op
.end
