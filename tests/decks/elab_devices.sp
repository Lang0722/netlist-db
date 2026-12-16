* every kind of device, with its values and its model
.param rbase=1k gain=2 lmin=0.1u
.option scale=1
.model nch nmos level=54 vth0=0.4
.model pch pmos level=54 vth0='-0.4-0.01*gain'
.model rpoly r rsh=10 tc1=0.001
.model cmim c cox=1m
.model dio d is=1e-14 n=1.05
.model npn1 npn bf=100
.model pnp1 pnp bf=50

* R, C, L: a value, a model and a value, a model alone, the value as a parameter
R1 a b 'rbase*2'
R2 a b rpoly 500 0.01 0.02
R3 a b rpoly l=10u w=1u
R4 a b r='rbase/4' tc1=0.5 m=4
R5 a b rbase
C1 b 0 1p
C2 b 0 cmim l=2u w=3u
C3 b 0 c=2p ic=0.5
L1 c 0 1n
L2 d 0 2n ic=1m
L3 e 0 lval
.param lval=3n

* V and I: DC, AC and a function of time
V1 a 0 1.8
V2 in 0 dc 'gain*0.5' ac 1 90
V3 clk 0 pulse(0 1.8 0 10p 10p 1n 2n)
I1 0 b 1m
I2 0 c dc=2m ac=0.1

* M: the places after the model, and three nodes
M1 d g s b nch l=lmin w=1u
M2 d g s b pch 0.2u 2u 1p 2p 3u 4u
M3 d g s nch l=0.2u w=1u nf=2 m=3
M4 d g s b nch l=0.2u w=1u ad=5p as=6p sa=0.1u

* Q and D
Q1 c b e npn1
Q2 c b e s pnp1 2 m=2
D1 a 0 dio
D2 a 0 dio 3 4u m=5

* E, F, G, H: linear, poly, pwl and an expression; a source named before its line
E1 e1 0 a b 'gain*2'
G1 g1 0 a b 1m
F1 f1 0 Vsense 3
H1 h1 0 Vsense 100
Vsense s1 0 0
E2 e2 0 poly(2) a 0 b 0 0 1 'gain'
G2 g2 0 pwl(1) a 0 0,0 1,1m
E3 e3 0 vol='v(a)*2'
F2 f2 0 poly(2) Vsense V1 0 1 2
H2 h2 0 Vnone 5

* K: inductors named before and after
K1 L1 L2 0.9
K2 L2 L4 k='gain/4'
K3 L1 Lnone 0.5
L4 f 0 4n

* a letter with no reader
J1 d g s jmod
.end
