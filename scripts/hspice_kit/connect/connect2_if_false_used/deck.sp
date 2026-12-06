* connect2_if_false_used: .connect in an .else branch that is taken, and in the .if branch that is not
.param p=0
.if (p>0)
.connect a c
.else
.connect a b
.endif
v1 a 0 2
r1 a 0 1k
r2 b c 1k
r3 c 0 1k
.option node
.op
.end
