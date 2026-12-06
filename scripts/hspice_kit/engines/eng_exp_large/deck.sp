* eng_exp_large: which expression engine HSPICE agrees with
.param z=0
.param p0 = 'exp(100)/1e40'
v0 n0 0 'p0'
r0 n0 0 1k
.param p1 = 'cosh(100)/1e40'
v1 n1 0 'p1'
r1 n1 0 1k
.op
.end
