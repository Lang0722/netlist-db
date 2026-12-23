* dollar_pwl: a `$` in quotes in a PWL
v1 a 0 pwl(0 '0.3 $ c' 1n 1)
r1 a 0 1k
.tran 1n 3n
.print tran v(a)
.end
