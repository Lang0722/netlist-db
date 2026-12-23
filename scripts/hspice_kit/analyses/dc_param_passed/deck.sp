* dc_param_passed: a parameter of a sweep that an X line passes
.param k=1
.subckt s p w=9
r1 p 0 'w*1k'
.ends
v1 a 0 1
x1 a s w='k*2'
.dc k 1 2 1
.print dc i(x1.r1)
.end
