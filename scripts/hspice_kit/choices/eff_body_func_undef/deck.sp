* eff_body_func_undef: a body `.param` with an undefined function that no line reads
.subckt cell a b w=2
.param z='nofunc(2)'
r1 a b 1k
.ends
v1 1 0 1
r0 1 0 1k
x1 1 0 cell
.op
.end
