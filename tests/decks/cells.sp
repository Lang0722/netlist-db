* Pairs of instances that differ in one thing, so that each needs a cell of its own
* (Elaborate.TheCellsAreTheFlatCircuit compares the cells with the flat circuit)
.option parhier=local
.model nch nmos level=1
.subckt load a
R1 a 0 1k
.ends

* one value of a device
.subckt res a k=1
R1 a 0 'k*1k'
.ends
Xres1 a res k=1
Xres2 a res k=2
.subckt dc a k=1
V1 a 0 'k'
.ends
Xdc1 b dc k=1
Xdc2 c dc k=2
.subckt acmag a k=1
V1 a 0 0 ac 'k'
.ends
Xacmag1 d acmag k=1
Xacmag2 e acmag k=2
.subckt acphase a k=1
V1 a 0 0 ac 1 'k*90'
.ends
Xacphase1 f acphase k=1
Xacphase2 g acphase k=2
.subckt pulse a k=1
V1 a 0 pulse(0 'k' 1n)
.ends
Xpulse1 h pulse k=1
Xpulse2 i pulse k=2
.subckt gain a b k=1
E1 b 0 a 0 'k'
.ends
Xgain1 a j gain k=1
Xgain2 a l gain k=2
.subckt behave a b k=1
E1 b 0 vol='v(a)*k'
.ends
Xbehave1 a m behave k=1
Xbehave2 a n behave k=2
.subckt couple a b k=1
L1 a 0 1n
L2 b 0 1n
K1 L1 L2 'k*0.1'
.ends
Xcouple1 a o couple k=1
Xcouple2 a p couple k=2
.subckt size a k=1
M1 a a 0 0 nch 'k*1u' 1u
.ends
Xsize1 a size k=1
Xsize2 a size k=2
.subckt param a k=1
M1 a a 0 0 nch w=1u l=1u as='k*1p'
.ends
Xparam1 a param k=1
Xparam2 a param k=2
.subckt mult a k=1
R1 a 0 1k m='k'
.ends
Xmult1 a mult k=1
Xmult2 a mult k=2
.subckt callmult a k=1
X1 a load m='k'
.ends
Xcallmult1 a callmult k=1
Xcallmult2 a callmult k=2

* what the instance finds above it: the card of a branch
.subckt uses a
M1 a a 0 0 nloc w=1u l=1u
.ends
.subckt corner a k=1
.if (k>1)
.model nloc nmos level=1 vto=0.1
.else
.model nloc nmos level=1 vto=0.2
.endif
X1 a uses
.ends
Xcorner1 a corner k=1
Xcorner2 a corner k=2

* a parameter, which a branch of the instance defines, but does not take
.subckt branch a fast=0
.if (fast==1)
.param k=5
.endif
R1 a 0 'k*1k'
.ends
.subckt above a k=1
X1 a branch
.ends
Xabove1 a above k=1
Xabove2 a above k=2

* a parameter that stands where the parser sees the model name
.subckt word a
M1 a a 0 0 nch k
.ends
.subckt words a k=1u
X1 a word
.ends
Xwords1 a words k=1u
Xwords2 a words k=2u

* calls in a ring: the instance that is left out (an error) depends on the path
.subckt ring1 a
R1 a 0 1k
X1 a ring2
.ends
.subckt ring2 a
R1 a 0 2k
X1 a ring1
.ends
.subckt ring3 a
X1 a ring2
.ends
Xring1 a ring1
Xring2 a ring3
.end
