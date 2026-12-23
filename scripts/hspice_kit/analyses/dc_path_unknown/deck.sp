* dc_path_unknown: a path that names no source
.subckt s a
v1 a 0 1
.ends
x1 a s
r1 a 0 1k
.dc x1.v9 1 2 1
.print dc v(a)
.end
