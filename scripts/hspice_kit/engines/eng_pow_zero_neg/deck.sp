* eng_pow_zero_neg: which expression engine HSPICE agrees with
.param z=0
.param p0 = 'pow(z,-1)'
v0 n0 0 'p0'
r0 n0 0 1k
.op
.end
