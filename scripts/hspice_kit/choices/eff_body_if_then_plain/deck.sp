* eff_body_if_then_plain: a branch that is taken has the bad text, and a later plain `.param` has the name
.subckt cell a b w=2
.if (1)
.param z='nope*2'
.endif
.param z=1
r1 a b 1k
.ends
v1 1 0 1
r0 1 0 1k
x1 1 0 cell
.op
.end
