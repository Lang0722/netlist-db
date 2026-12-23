* comment_in_override: a `*` line in a quoted override
.subckt s p w=1
r1 p 0 'w*1k'
.ends
v1 a 0 1
x1 a s w='2
* c
+ *2'
.op
.end
