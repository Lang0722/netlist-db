* pwl_repeat_bare_value: a PWL with no parentheses, then `r 1n`
v1 a 0 pwl 0 0.3 1n 1 2n 0.5 r 1n
r1 a 0 1k
.tran 1n 6n
.print tran v(a)
.end
