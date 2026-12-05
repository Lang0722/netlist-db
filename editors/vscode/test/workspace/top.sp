* top deck
.include 'cells.inc'
.lib 'models.lib' tt
.param vdd_v=1.8 half='vdd_v/2'
x1 in out vdd 0 inv wn=2u
r1 out 0 'half*1k'
m1 out in 0 0 nch w=1u
.subckt local a b
r1 a b 1k
.ends
x2 in out local
r9 a
.end
