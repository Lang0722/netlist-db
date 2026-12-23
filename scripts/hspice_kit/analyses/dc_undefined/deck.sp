* dc_undefined: a stop that no line defines
v1 a 0 1
r1 a 0 1k
.dc v1 0 nosuch 0.1
.print dc v(a)
.end
