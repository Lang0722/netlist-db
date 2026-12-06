* eng_zero_div_zero: which expression engine HSPICE agrees with
.param z=0
.param p0 = 'z/z'
v0 n0 0 'p0'
r0 n0 0 1k
.op
.end
