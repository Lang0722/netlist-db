* pwl_odd: a PWL with an odd count of values
v1 a 0 pwl(0 0 1n)
r1 a 0 1k
.tran 1n 3n
.print tran v(a)
.end
