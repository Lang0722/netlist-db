* point_if_through_param: an `.if` reads it through a parameter
.param q='k*2'
v1 a 0 1
.if (q > 0)
r1 a 0 1k
.else
r1 a 0 5k
.endif
.dc k 3 5 1
.op
.print dc i(r1)
.end
