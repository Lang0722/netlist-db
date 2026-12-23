* an element reads a parameter that only the X line of another instance gives
.subckt cell a b w=1k
r1 a b w
.ends
.subckt plain a b
r1 a b 'wz*2'
.ends
xc 1 0 cell wz=5k
xp 1 0 plain
v1 1 0 1
.op
.end
