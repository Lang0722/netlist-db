* eff_body_self: a body `.param` that reads itself, and that no line reads
.subckt cell a b w=2
.param z='z*2'
r1 a b 1k
.ends
v1 1 0 1
r0 1 0 1k
x1 1 0 cell
.op
.end
