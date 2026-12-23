* .option scale on a BSIM4 mosfet: ad as pd ps sa sb sd, not nrd nrs sca
.option scale=0.5u list post=0
.model n nmos level=54 version=4.5
m1 d g 0 0 n l=1 w=2 ad=3 as=5 pd=7 ps=9 nrd=11 nrs=13 sa=19 sb=21 sd=23 nf=1 sca=0.1 scb=0.2 scc=0.3 m=2
vd d 0 1
vg g 0 1
.op
.end
