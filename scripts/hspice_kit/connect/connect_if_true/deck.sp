* connect_if_true: a .connect in the branch of an .if that is taken
.option node
.param p=1
.if (p>0)
.connect a b
.endif
v1 a 0 2
r1 a 0 1k
r2 b c 1k
r3 c 0 1k
.op
.end
