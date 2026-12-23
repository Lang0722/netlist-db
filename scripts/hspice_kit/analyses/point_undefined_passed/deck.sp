* point_undefined_passed: a value of an X line reads it
.subckt s p w=1
r1 p 0 'w*1k+1k'
.ends
v1 a 0 1
x1 a s w='k'
.dc k 1 2 1
.op
.print dc i(x1.r1)
.end
