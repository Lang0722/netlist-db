* ends_missing: a `.subckt` with no `.ends`
v1 a 0 1
r1 a 0 1k
x1 a 0 s
.op
.subckt s p q
r1 p q 1k
.end
