* point_undefined_if: an `.if` condition reads it
v1 a 0 1
.if (k > 0)
r1 a 0 1k
.else
r1 a 0 5k
.endif
.dc k 1 2 1
.print dc i(r1)
.end
