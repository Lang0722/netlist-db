* point_m: `m` of an X line and of an R line
.param k=1
v1 a 0 1
r1 a 0 1k m='k'
.subckt s p
r2 p 0 1k
.ends
x1 a s m='k'
.dc k 1 3 1
.print dc i(r1) i(v1)
.end
