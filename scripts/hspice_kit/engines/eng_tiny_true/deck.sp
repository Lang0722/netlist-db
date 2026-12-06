* eng_tiny_true: which expression engine HSPICE agrees with
.param z=0
.param p0 = '1e-30 ? 1 : 2'
v0 n0 0 'p0'
r0 n0 0 1k
.param p1 = '1e-27 ? 1 : 2'
v1 n1 0 'p1'
r1 n1 0 1k
.param p2 = '1e-30 || z'
v2 n2 0 'p2'
r2 n2 0 1k
.op
.end
