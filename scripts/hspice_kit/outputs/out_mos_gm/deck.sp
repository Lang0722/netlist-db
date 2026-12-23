* out_mos_gm: gm(m1)
.model nch nmos level=1 vto=0.5 kp=1m
v1 d 0 1
v2 g 0 1
m1 d g 0 0 nch w=1u l=1u
.tran 1n 2n
.print tran gm(m1) v(d)
.end
