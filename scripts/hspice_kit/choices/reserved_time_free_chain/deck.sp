* reserved_time_free_chain: a parameter reads `time`, which no line defines, in a `.tran`
.param q='time*1e12'
v1 a 0 1
r1 a 0 'q+1k'
.tran 1n 2n
.print tran i(r1)
.end
