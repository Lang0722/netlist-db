* pwl_repeat_in_delay: `r td=1n` in the parentheses of a PWL
v1 a 0 pwl(0 0.3 1n 1 2n 0.5 r td=1n)
r1 a 0 1k
.tran 1n 6n
.print tran v(a)
.end
