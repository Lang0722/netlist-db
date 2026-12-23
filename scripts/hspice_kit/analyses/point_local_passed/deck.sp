* point_local_passed: `parhier=local`: a default of a subckt has the name of the sweep, another one reads it
.option parhier=local
.param k=1
.subckt s p k=5 w='k*1k'
r1 p 0 'w'
.ends
v1 a 0 1
x1 a s
r2 a 0 'k*1k'
.dc k 1 2 1
.print dc i(x1.r1) i(r2)
.end
