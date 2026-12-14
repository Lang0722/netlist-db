* A library: no element at the top level, so each subckt is shown with
* its default parameters.
.param wtop=3u
.model nch.1 nmos lmin=1e-7 lmax=1e-6 wmin=1e-7 wmax=1e-4
.model nch.2 nmos lmin=1e-6 lmax=1e-4 wmin=1e-7 wmax=1e-4
.subckt inv in out wn=1u ln=0.2u
M1 out in 0 0 nch l=ln w=wn
M2 out in 1 1 nch l='ln*10' w=wtop
.ends
.subckt buf in out size=2
X1 in mid inv wn='1u*size'
X2 mid out inv ln=3u
.ends
.subckt broken in out
M1 out in 0 0 nch l=nowhere w=1u
X1 in out missing
.ends
