* values
.param vdd_v=1.8 half='vdd_v/2'
.subckt inv a y wn=1u
mn y a 0 0 nch w='wn*2' l=0.1u
r1 a y 'wn*1e9'
.ends
x1 in out inv wn=2u
x2 in out inv
r1 out 0 'half*1k'
.subckt lone a b k=3
r1 a b 'k*1k'
.ends
.subckt once a b g=2
r1 a b 'g*10'
.ends
x3 in out once
.model nch nmos level=1
.end
