* eff_body_unused_cell: a body `.param` with an undefined name in a subckt that nothing calls
.subckt other a b
.param z='nope*2'
r1 a b 1k
.ends
v1 1 0 1
r0 1 0 1k
.op
.end
