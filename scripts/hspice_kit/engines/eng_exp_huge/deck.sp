* eng_exp_huge: which expression engine HSPICE agrees with
.param z=0
.param p0 = 'exp(1000)'
v0 n0 0 'p0'
r0 n0 0 1k
.op
.end
