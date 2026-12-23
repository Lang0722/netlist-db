* the default sizes with the scale
.option scale=0.5u defl=2 defw=3 list post=0
.model n nmos level=1 vto=0.4 cj=1e-3 cjsw=1e-9
m1 d g 0 0 n
m2 d g 0 0 n l=1 w=2 ad=3 pd=7
vd d 0 1
vg g 0 0.6
.op
.end
