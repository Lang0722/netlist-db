* pwl_repeat_two_values: two `R` in a PWL, with values
v1 a 0 pwl(0 0 1n 1 2n 0) r 1n r 0
r1 a 0 1k
.tran 1n 5n
.print tran v(a)
.end
