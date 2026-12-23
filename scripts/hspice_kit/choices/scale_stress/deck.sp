* .option scale on sc, on sa1 sb1 sw1 and on sa sb: the results of scale_stress_meters
.option scale=0.5u list post=0
.model n nmos level=54 version=4.5 wpemod=1 web=2 wec=3 kvth0we=0.05 k2we=0.01 ku0we=0.01 scref=1u
+ saref=1u sbref=1u kvth0=-2e-8 ku0=-2e-8 stimod=1
m1 d g 0 0 n l=1 w=2 sc=2
m2 d g 0 0 n l=1 w=2 sa1=2 sb1=3 sw1=2
m3 d g 0 0 n l=1 w=2 sa=2 sb=3
vd d 0 1
vg g 0 0.6
.op
.end
