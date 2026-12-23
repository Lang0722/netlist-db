* the same in meters
.option list post=0
.model dm d level=3 is=1e-6 cj=1e-3 cjsw=1e-9 xm=0 xp=0 xw=0 xoi=10000 xom=10000
d1 d 0 dm w=1u l=1.5u wp=2u lp=2.5u wm=3u lm=3.5u
vd d 0 1
vg g 0 0.6
.op
.end
