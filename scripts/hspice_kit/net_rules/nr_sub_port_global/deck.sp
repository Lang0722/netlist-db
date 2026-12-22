* nr_sub_port_global: .connect of a port and a .global name, the port first
.global vdd
.subckt s p
.connect p vdd
r1 p 0 1k
r2 vdd 0 2k
.ends
v1 vdd 0 1
v2 a 0 2
x1 a s
.op
.end
