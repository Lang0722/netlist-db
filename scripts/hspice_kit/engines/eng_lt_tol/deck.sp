* eng_lt_tol: which expression engine HSPICE agrees with
.param z=0
.param p0 = '1 < 1+1e-14 ? 1 : 2'
v0 n0 0 'p0'
r0 n0 0 1k
.param p1 = '1+1e-14 > 1 ? 1 : 2'
v1 n1 0 'p1'
r1 n1 0 1k
.param p2 = '1 == 1+1e-14 ? 1 : 2'
v2 n2 0 'p2'
r2 n2 0 1k
.op
.end
