* eng_pow_zero: which expression engine HSPICE agrees with
.param z=0
.param p0 = 'pow(z,0)'
v0 n0 0 'p0'
r0 n0 0 1k
.param p1 = 'pow(z,2)'
v1 n1 0 'p1'
r1 n1 0 1k
.param p2 = 'pwr(z,0)'
v2 n2 0 'p2'
r2 n2 0 1k
.op
.end
