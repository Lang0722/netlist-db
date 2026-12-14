* model cards: of the top level, of a subckt (one for each set of values), bins, an `.if` branch
.param corner=1 tox=2n
.model nch.1 nmos level=54 lmin=0.1u lmax=1u wmin=0.1u wmax=10u vth0=0.40 toxe=tox
.model nch.2 nmos level=54 lmin=1u lmax=10u wmin=0.1u wmax=10u vth0=0.45 toxe='tox*1.1'
.model pch pmos level=54 vth0=-0.4

.if (corner == 1)
.model res r rsh=10
.else
.model res r rsh=12
.endif

* a macro model: the card depends on the parameters of the instance
.subckt nmac d g s b w=1u l=0.1u dvt=0
.model nlocal nmos level=54 vth0='0.4+dvt' w0=w
Mmain d g s b nlocal l=l w=w
.ends

* a card of a subckt seen from an instance below it
.subckt outer a b
.model dloc d is='1e-14*area0'
.param area0=2
Xin a b inner
.ends
.subckt inner a b
D1 a b dloc
D2 a b dloc 3
.ends

M1 d g 0 0 nch l=0.5u w=1u
M2 d g 0 0 nch l=2u w=1u
M3 d g 0 0 nch l=0.2u w=2u
M4 d g vdd vdd pch l=0.5u w=1u
Xm1 d g 0 0 nmac
Xm2 d g 0 0 nmac w=1u
Xm3 d g 0 0 nmac dvt=0.02
Xm4 d g 0 0 nmac dvt='0.01*2'
Xm5 d g 0 0 nmac w=2u
Xo1 a b outer
Xo2 a b outer
R1 a b res l=1u w=1u

* errors: no model, a model of another type, a parameter of a card that cannot be computed
.model broken d is=nowhere
D3 a b nomodel
D4 a b pch
D5 a b broken
Q1 a b 0 res
C1 a b res l=1u w=1u
.end
