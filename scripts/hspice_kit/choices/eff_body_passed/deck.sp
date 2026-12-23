* eff_body_passed: a body `.param` that reads an undefined name, and the X line passes a value for it
.subckt cell a b w=2
.param z='nope*2'
r1 a b 1k
.ends
v1 1 0 1
r0 1 0 1k
x1 1 0 cell z=3
.op
.end
