* c_scale_tc: `dtemp`, `tnom` and `scale` with TC1 on a C line
.option tnom=50 list
v1 a 0 1
r1 a 0 1k
c1 a 0 1p tc1=0.004 scale=2 dtemp=20
.temp 125
.op
.end
