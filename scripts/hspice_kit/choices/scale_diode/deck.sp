* scale: diodes
.option scale=0.5u list post=0
.model dj d level=1 is=1e-6 cj=1e-3 cjsw=1e-9
.model dm d level=3 is=1e-6 cj=1e-3 cjsw=1e-9
d1 d 0 dj area=3 pj=5
d2 d 0 dj 3 5
d3 d 0 dm area=3 pj=5
d4 d 0 dm w=2 l=3
d5 d 0 dm w=2 l=3 pj=7
d6 d 0 dj w=2 l=3
vd d 0 1
vg g 0 1
.op
.end
