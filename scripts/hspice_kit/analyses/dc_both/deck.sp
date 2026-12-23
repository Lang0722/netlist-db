* dc_both: a name that is a source and a parameter
.param v1=3
v1 a 0 5
r1 a 0 1k
r2 b 0 1k
v2 b 0 'v1'
.dc v1 1 2 1
.print dc v(a) v(b)
.end
