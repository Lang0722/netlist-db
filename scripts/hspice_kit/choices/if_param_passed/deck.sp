* if_param_passed: an `.if` condition in a body that reads a value of the X line
.subckt s p w=1
.if (w>1)
r1 p 0 1k
.else
r1 p 0 5k
.endif
.ends
v1 a 0 1
x1 a s
x2 a s w=2
.op
.end
