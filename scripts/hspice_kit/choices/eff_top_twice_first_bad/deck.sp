* eff_top_twice_first_bad: the first of two top-level `.param`s of one name reads an undefined name
v1 1 0 1
r0 1 0 1k
.param z='nope*2'
.param z=1
.op
.end
