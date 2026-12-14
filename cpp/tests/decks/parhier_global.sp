* Which value a parameter has with `.option parhier=global`.
.option parhier=global
.model nch.1 nmos lmin=1e-7 lmax=1e-6 wmin=1e-7 wmax=1e-4
.model nch.2 nmos lmin=1e-6 lmax=1e-4 wmin=1e-7 wmax=1e-4
.param l=2u w=5u k=3u

* set at the top level, as a default of the subckt, and on the X line
.subckt cell a b l=0.5u w=1u
M1 a b a b nch l=l w=w
.ends
X1 a b cell
X2 a b cell l=0.2u
X3 a b cell w=k

* set in the body of the subckt
.subckt body a b
.param l=0.3u
M1 a b a b nch l=l w=w
.ends
X4 a b body
X5 a b body l=4u

* two levels: the value passed on the way down
.subckt mid a b l=0.4u
X1 a b cell l=l
X2 a b cell
.ends
X6 a b mid
X7 a b mid l=3u

* a value that reads its own name reads the level above
.subckt same a b
.param k='k*2'
M1 a b a b nch l=0.5u w=k
.ends
X8 a b same
X9 a b same k=1u
.end
