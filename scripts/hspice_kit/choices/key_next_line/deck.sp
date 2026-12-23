* key_next_line: `w=` at the end of a line and its value on the next
.subckt s p w=1
r1 p 0 'w*1k'
.ends
.param a=
+ 5
v1 a 0 1
x1 a s w=
+ 5
r2 a 0 'a*1k'
.op
.end
