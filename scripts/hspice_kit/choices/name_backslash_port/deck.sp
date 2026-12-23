* name_backslash_port: a port `p\[0\]` that the body names `p[0]`
.subckt s p\[0\] q
r1 p[0] q 1k
r2 p[0] q 1k
.ends
v1 a 0 1
x1 a 0 s
.op
.end
