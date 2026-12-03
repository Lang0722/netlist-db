* connect_if_false: a .connect in the branch of an .if that is not taken: is it applied
.option node
.param p=0
.if (p>0)
.connect a b
.endif
v1 a 0 2
r1 a 0 1k
r2 b c 1k
r3 c 0 1k
.op
.end
