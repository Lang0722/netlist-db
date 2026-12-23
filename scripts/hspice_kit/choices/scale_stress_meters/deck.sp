* the devices of scale_stress with their sizes in meters
.option list post=0
.model n nmos level=54 version=4.5 wpemod=1 web=2 wec=3 kvth0we=0.05 k2we=0.01 ku0we=0.01 scref=1u
+ saref=1u sbref=1u kvth0=-2e-8 ku0=-2e-8 stimod=1
m1 d g 0 0 n l=0.5u w=1u sc=1u
m2 d g 0 0 n l=0.5u w=1u sa1=1u sb1=1.5u sw1=1u
m3 d g 0 0 n l=0.5u w=1u sa=1u sb=1.5u
vd d 0 1
vg g 0 0.6
.op
.end
