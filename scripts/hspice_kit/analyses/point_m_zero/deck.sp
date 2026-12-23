* point_m_zero: `m` of an X line is 0 at the second point
.param k=1
v1 a 0 1
.subckt s p
r2 p 0 1k
.ends
x1 a s m='k'
r1 a 0 1k
.dc k 1 0 -1
.print dc i(v1)
.end
