* two levels
.param lv=1 lx=3
.option list post=0 scale=0.5u
.model dd d level=3 level=1 is=1e-6
d1 d 0 dd area=3
vd d 0 1
vg g 0 1
rd d 0 1k
rg g 0 1k
.op
.end
