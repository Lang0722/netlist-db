* pwl_repeat_two: two `R` in a PWL
v1 a 0 pwl(0 0 1n 1 2n 0) r r
r1 a 0 1k
.tran 1n 5n
.print tran v(a)
.end
