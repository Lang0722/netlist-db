* nr_port_gnd_tied: a port named gnd that the X line ties to ground
.global vdd
.subckt cell a vdd gnd
r1 a gnd 1k
r2 vdd 0 2k
.ends
v1 p 0 3
v2 q 0 1
v3 vdd 0 5
rl vdd 0 1k
x1 p q 0 cell
.op
.end
