* name_backslash_subckt: does `s[1]` find `.subckt s\[1\]`
.subckt s\[1\] p q
r1 p q 1k
.ends
v1 a 0 1
x1 a 0 s[1]
.op
.end
