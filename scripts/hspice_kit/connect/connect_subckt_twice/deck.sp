* connect_subckt_twice: a .connect in a subckt that two instances use: each instance joins its own nodes
.option node
.subckt s p q
.connect n p
r1 n q 1k
.ends
v1 a 0 2
x1 a b s
x2 a c s
r2 b 0 1k
r3 c 0 2k
.op
.end
