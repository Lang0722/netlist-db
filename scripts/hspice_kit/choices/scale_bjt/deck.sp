* scale: a bjt
.option scale=0.5u list post=0
.model q npn is=1e-15 bf=100
q1 d g 0 q area=3 areab=5 areac=7
q2 d g 0 0 q 3
vd d 0 1
vg g 0 1
.op
.end
