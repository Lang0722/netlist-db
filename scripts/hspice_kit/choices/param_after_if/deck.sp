* param_after_if: a `.param` after an `.if` block that defines the name
.if (1)
.param k=1
.endif
.param k=2
v1 a 0 1
r1 a 0 'k*1k'
.op
.end
