* ends_outer_name: `.ends` with the name of the outer subckt of two
.subckt o p q
.subckt s p q
r1 p q 1k
.ends o
x1 p q s
.ends s
v1 a 0 1
x1 a 0 o
.op
.end
