* a region in a body, and one that starts in a body
v1 a 0 1
.subckt cell a b
.prot
r1 a b 1k
.ends
.unprot
x1 a 0 cell
r2 a 0 2k
.op
.end
