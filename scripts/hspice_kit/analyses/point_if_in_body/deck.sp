* point_if_in_body: an `.if` in a body reads the parameter that only a sweep names
v1 a 0 1
.subckt s p
.if (k > 0)
r1 p 0 1k
.else
r1 p 0 5k
.endif
.ends
x1 a s
.dc k 3 5 1
.op
.print dc i(x1.r1)
.end
