* connect_two_ports: two ports of one subckt connected: does HSPICE reject it (subcircuit definition duplicates node)
.option node
.subckt s p q
.connect p q
r1 p 0 1k
.ends
v1 a 0 2
x1 a b s
r2 b 0 1k
.op
.end
