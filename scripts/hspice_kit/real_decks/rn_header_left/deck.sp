* rn_header_left: a word after the parameters of a .subckt line
.subckt s a b w=1 l=2 c
r1 a b 1k
.ends
v1 n 0 1
x1 n 0 s
.op
.end
