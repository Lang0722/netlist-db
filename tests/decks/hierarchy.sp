* Models and sizes through subckt instances.
.param dxln=0 wtop=3u
.model nch.1 nmos lmin=1e-7 lmax=1e-6 wmin=1e-7 wmax=1e-4
.model nch.2 nmos lmin=1e-6 lmax=1e-4 wmin=1e-7 wmax=1e-4

* a macro model: its own bins hide the ones outside, and their limits read
* the parameters of the instance
.subckt nch_mac d g s b l=1u w=1u nf=1 mismatch=0
.param dlmis='1e-9*mismatch'
MAIN d g s b nch l=l w=w nf=nf
.model nch.1 nmos lmin='1e-7-(dxln+dlmis)' lmax='5e-7-(dxln+dlmis)' wmin=1e-7 wmax=1e-5
.model nch.2 nmos lmin='5e-7-(dxln+dlmis)' lmax=1e-5 wmin=1e-7 wmax=1e-5
.ends

.subckt inv in out vdd vss wn=1u ln=0.2u
XN out in vss vss nch_mac l=ln w=wn
XP out in vdd vdd nch_mac l='ln*4' w='wn*2' nf=2
M1 out in vss vss nch l=ln w=wtop
.ends

.subckt buf in out vdd vss size=1
X1 in mid vdd vss inv wn='1u*size'
X2 mid out vdd vss inv wn='2u*size' ln=0.5u
* `m` is a multiplier of the instance, not a parameter of the subckt
X3 mid out vdd vss inv m=4
.ends

X1 a b vdd vss inv
X2 a b vdd vss inv wn=4u ln=1u
X3 a b vdd vss buf
X4 a b vdd vss buf size=3
X5 a b vdd vss nch_mac l=0.5u mismatch=1
X6 a b vdd vss nch_mac l=0.5u mismatch=-1
M1 a b vss vss nch l=0.5u w=wtop

* a subckt inside a subckt is known only there
.subckt outer a b
.subckt inner a b
M1 a b a b nch l=2u w=1u
.ends
X1 a b inner
.ends
X7 a b outer
X8 a b inner
.end
