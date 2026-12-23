* dc_in_body: `.dc` in the body of a subckt, of a source of the body
.subckt s a
v1 a 0 1
r1 a 0 1k
.dc v1 1 2 1
.ends
x1 a s
.print dc v(a)
.end
