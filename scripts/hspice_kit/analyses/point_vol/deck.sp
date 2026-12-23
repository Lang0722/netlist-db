* point_vol: an E line whose expression reads the parameter
.param k=1
v1 a 0 1
r1 a 0 1k
e1 b 0 vol='k*v(a)'
r2 b 0 1k
.dc k 1 3 1
.print dc v(b)
.end
