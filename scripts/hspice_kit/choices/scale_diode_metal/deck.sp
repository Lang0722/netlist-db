* metal and poly with the scale
.option scale=0.5u list post=0
.model dm d level=3 is=1e-6 cj=1e-3 cjsw=1e-9 xm=0 xp=0 xw=0 xoi=10000 xom=10000
d1 d 0 dm w=2 l=3 wp=4 lp=5 wm=6 lm=7
vd d 0 1
vg g 0 0.6
.op
.end
