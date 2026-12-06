* eng_max_three: which expression engine HSPICE agrees with
.param z=0
.param p0 = 'max(1,2,3)'
v0 n0 0 'p0'
r0 n0 0 1k
.param p1 = 'min(3,1,2)'
v1 n1 0 'p1'
r1 n1 0 1k
.op
.end
