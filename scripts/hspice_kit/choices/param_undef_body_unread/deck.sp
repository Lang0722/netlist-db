* param_undef_body_unread: a body `.param` that reads an undefined name, and that no line reads
.subckt s p
.param z='nowhere*2'
r1 p 0 1k
.ends
v1 a 0 1
r0 a 0 1k
x1 a s
.op
.end
