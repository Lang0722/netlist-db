* pwl_repeat_in_and_after: `r=1n` in the parentheses of a PWL and `r` after them
v1 a 0 pwl(0 0.3 1n 1 2n 0.5 r=1n) r
r1 a 0 1k
.tran 1n 6n
.print tran v(a)
.end
