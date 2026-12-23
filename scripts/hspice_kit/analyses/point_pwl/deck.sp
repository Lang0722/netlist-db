* point_pwl: a time and a value of a PWL source
.param k=1
v1 a 0 pwl(0 0 'k*1n' 'k')
r1 a 0 1k
.tran 1n 3n sweep k 1 2 1
.print tran v(a)
.end
