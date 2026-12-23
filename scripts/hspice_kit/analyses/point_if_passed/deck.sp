* point_if_passed: an `.if` in a body reads it through a value of the X line
v1 a 0 1
.subckt s p w=1
.if (w > 0)
r1 p 0 1k
.else
r1 p 0 5k
.endif
.ends
x1 a s w='k'
.dc k 3 5 1
.op
.print dc i(x1.r1)
.end
