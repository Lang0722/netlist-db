* if_temper_param: a parameter that reads `temper`, in an `.if` condition
.param j=temper
v1 a 0 1
.if (j>50)
r1 a 0 1k
.else
r1 a 0 5k
.endif
.op
.end
