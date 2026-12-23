* dc_param_if: an `.if` condition that reads the parameter of a sweep
.param k=1
v1 a 0 1
.if (k>1.5)
r1 a 0 1k
.else
r1 a 0 5k
.endif
.dc k 1 2 1
.print dc i(r1)
.end
