* ends_wrong_name: `.ends` with the name of another subckt
.subckt s p q
r1 p q 1k
.ends t
v1 a 0 1
x1 a 0 s
.op
.end
