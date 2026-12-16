* what an elaboration reports, with the rest of the circuit still there
.param k=1
.model nch nmos level=54
.subckt leaf a b r=1k
R1 a b r
.ends
.subckt loop a b
Xagain a b loop
R1 a b 1
.ends
.subckt cond a b sel=1
.if (sel > nothere)
R1 a b 1
.else
R1 a b 2
.endif
R2 a b 3
.ends

X1 a b leaf
X2 a b leaf r=unknown_param
X3 a b nosuch
X4 a leaf
X5 a b loop
X6 a b cond
X7 a b leaf m=bad_m
R1 a b 'k*undefined1'
R2 a b 1k tc1=undefined2
C1 a b 'v(a)*1p'
V1 a 0 dc=undefined3
M1 a b 0 0 nch l=1u w=undefined4
M2 a b 0 0 nomodel l=1u w=1u
M3 a b 0 0 nch l=1u w=1u m=0
F1 a 0 Vmissing 2
K1 Lx Ly 0.5
E1 a 0 b 0 undefined5
T1 a 0 b 0 z0=50 td=1n
.end
