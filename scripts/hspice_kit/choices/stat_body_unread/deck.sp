* stat_body_unread: a body `.param` with a statistical function in quotes that no line reads
.subckt s p
.param z='agauss(1,0.1,3)'
r1 p 0 1k
.ends
v1 a 0 1
r0 a 0 1k
x1 a s
.op
.end
