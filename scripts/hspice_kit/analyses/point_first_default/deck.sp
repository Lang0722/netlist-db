* point_first_default: a `.subckt` default of the name, `parhier=global`
.subckt s p k=9
r1 p 0 'k*1k+1k'
.ends
v1 a 0 1
x1 a s
.dc k 3 5 1
.op
.print dc i(x1.r1)
.end
