* dc_param_if_passed: an `.if` condition in a body that reads a passed value of the sweep
.param k=1
.subckt s p w=1
.if (w>1)
r1 p 0 1k
.else
r1 p 0 5k
.endif
.ends
v1 a 0 1
x1 a s w='k'
.dc k 1 2 1
.print dc i(x1.r1)
.end
