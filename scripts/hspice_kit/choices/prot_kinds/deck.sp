* a plain .prot region: what is in it is used
.prot
.param rv=2k
.model nch nmos level=1 vto=0.5
.subckt cell a b w=1k
r1 a b w
.ends
.option scale=1u
.global vdd
r9 vdd 0 3k
.unprot
v1 vdd 0 1
r2 vdd 0 rv
x1 vdd 0 cell w=4k
m1 vdd vdd 0 0 nch w=2 l=1
.op
.end
