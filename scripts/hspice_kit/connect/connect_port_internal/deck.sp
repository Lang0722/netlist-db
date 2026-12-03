* connect_port_internal: a port of a subckt connected to an internal node: is the internal node the port's net
.option node
.subckt s p q
.connect n p
r1 n q 1k
.ends
v1 a 0 2
x1 a b s
r2 b 0 1k
.op
.end
