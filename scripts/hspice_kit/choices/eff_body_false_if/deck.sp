* eff_body_false_if: a body `.param` with an undefined name in a branch that is not taken
.subckt cell a b w=2
.if (0)
.param z='nope*2'
.endif
r1 a b 1k
.ends
v1 1 0 1
r0 1 0 1k
x1 1 0 cell
.op
.end
