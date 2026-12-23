* if_temper_param_body: the same in a body
.subckt s p
.param j=temper
.if (j>50)
r1 p 0 1k
.else
r1 p 0 5k
.endif
.ends
v1 a 0 1
x1 a s
.op
.end
