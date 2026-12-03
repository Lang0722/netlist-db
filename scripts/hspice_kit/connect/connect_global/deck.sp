* connect_global: a node of a subckt connected to a .global name: is it that net
.option node
.global vdd
vsup vdd 0 2
.subckt s a
.connect n vdd
r1 n a 1k
.ends
x1 out s
r2 out 0 1k
.op
.end
