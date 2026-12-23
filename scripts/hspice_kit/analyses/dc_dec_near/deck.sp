* dc_dec_near: `dec 1` with a stop a little past a decade
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.dc v1 dec 1 1 100.0001
.print dc v(a)
.end
