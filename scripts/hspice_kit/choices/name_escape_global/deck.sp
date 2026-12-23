* name_escape_global: `.global g\[1\]` and the node `g[1]` in a body
.global g\[1\]
.subckt s p
r1 p g[1] 1k
.ends
v1 g[1] 0 1
x1 0 s
.op
.end
