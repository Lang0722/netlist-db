* pwl_td_spaces: `td = 1n` in the parentheses of a PWL
v1 a 0 pwl(0 0 1n 1 2n 0 td = 1n)
r1 a 0 1k
.tran 1n 5n
.print tran v(a)
.end
