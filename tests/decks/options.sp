* The options the selector reads: scale, scalm, wl, wnflag.
.option scale=1e-6 scalm=0.5
.option wl
.option wnflag=0
.model nch.1 nmos lmin=2e-7 lmax=2e-6 wmin=2e-7 wmax=2e-4
.model nch.2 nmos lmin=2e-6 lmax=2e-4 wmin=2e-7 wmax=2e-4
* sizes in units of `scale`; with `wl`, W before L
M1 d g s b nch 2 0.5
M2 d g s b nch l=0.5 w=2
M3 d g s b nch l=1 w=2
M4 d g s b nch l=1.5 w=8 nf=4
M5 d g s b nch l=1.5 w=8 nf=4 wnflag=1
.subckt cell a b
M1 a b a b nch 4 0.9
.ends
X1 a b cell
.end
