* nr_sub_global_port: .connect of a .global name and a port, the global first
.global vdd
.subckt s p
.connect vdd p
r1 p 0 1k
r2 vdd 0 2k
.ends
v1 vdd 0 1
v2 a 0 2
x1 a s
.op
.end
