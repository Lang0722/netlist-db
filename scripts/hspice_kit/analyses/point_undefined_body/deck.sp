* point_undefined_body: a body reads it
.subckt s p
r1 p 0 'k*1k+1k'
.ends
v1 a 0 1
x1 a s
.dc k 1 2 1
.op
.print dc i(x1.r1)
.end
