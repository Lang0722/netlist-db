* dc_back_negative: a stop value below the start, with a negative step
v1 a 0 1
r1 a 0 1k
.dc v1 1 0 -0.5
.print dc v(a)
.end
