* eff_body_div_zero: a body `.param` with 1/0 that no line reads
.subckt cell a b w=2
.param z='1/0'
r1 a b 1k
.ends
v1 1 0 1
r0 1 0 1k
x1 1 0 cell
.op
.end
