* point_bin_back: the same, the value of the deck is in the second bin
.param k=2.5u
.model nch.1 nmos level=54 version=4.7 vth0=0.25 lmin=0.1u lmax=1u wmin=0.1u wmax=100u
.model nch.2 nmos level=54 version=4.7 vth0=0.75 lmin=1u lmax=10u wmin=0.1u wmax=100u
vd d 0 1
vg g 0 0.5
m1 d g 0 0 nch w=10u l='k'
.dc k 0.5u 2.5u 1u
.print dc i(vd)
.end
