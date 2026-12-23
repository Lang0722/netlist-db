* dc_in_instance: a source in an instance, `x1.v1`
.subckt s p
v1 p 0 5
r1 p 0 1k
.ends
x1 a s
r2 a 0 1k
.dc x1.v1 1 2 1
.print dc v(a)
.end
