* nr_port_twice: a .subckt line that writes one port twice
.subckt dup p p q
r1 p q 1k
.ends
v1 a 0 1
v2 b 0 2
rc c 0 1k
xd a b c dup
.op
.end
