* point_default: a default of a `.subckt` line that reads the parameter
.param k=1
.subckt s p w='k*1k'
r1 p 0 'w'
.ends
v1 a 0 1
x1 a s
.dc k 1 2 1
.print dc i(x1.r1)
.end
