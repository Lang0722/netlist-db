* eff_body_twice_first_bad: the first of two body `.param`s of one name reads an undefined name
.subckt cell a b w=2
.param z='nope*2'
.param z=1
r1 a b 1k
.ends
v1 1 0 1
r0 1 0 1k
x1 1 0 cell
.op
.end
