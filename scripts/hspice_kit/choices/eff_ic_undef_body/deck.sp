* eff_ic_undef_body: an `.ic` in a body with an undefined name
.subckt cell a b w=2
.ic v(a)='nope*2'
r1 a b 1k
.ends
v1 1 0 1
r0 1 0 1k
x1 1 0 cell
.op
.end
