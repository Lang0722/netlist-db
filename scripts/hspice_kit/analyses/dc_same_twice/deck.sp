* dc_same_twice: one source as both variables
v1 a 0 1
r1 a 0 1k
.dc v1 1 2 1 v1 5 6 1
.print dc v(a)
.end
