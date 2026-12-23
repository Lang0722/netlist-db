* pwl_repeat_in_last: `r=2n` in the parentheses of a PWL whose last time is 2n
v1 a 0 pwl(0 0.3 1n 1 2n 0.5 r=2n)
r1 a 0 1k
.tran 1n 6n
.print tran v(a)
.end
