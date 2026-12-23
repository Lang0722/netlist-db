* eff_default_then_body: a default that reads an undefined name, and a body `.param` of the same name
.subckt cell a b w='nope*2'
.param w=3
r1 a b 1k
.ends
v1 1 0 1
r0 1 0 1k
x1 1 0 cell
.op
.end
