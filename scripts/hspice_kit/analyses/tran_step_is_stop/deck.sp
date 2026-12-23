* tran_step_is_stop: a step that is the stop: `1n 1n`
v1 a 0 1
r1 a 0 1k
.tran 1n 1n
.print tran v(a)
.end
