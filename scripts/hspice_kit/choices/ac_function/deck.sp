* ac_function: `ac 1 sin(0,1,1meg)` with no space in the function
v1 a 0 ac 1 sin(0,1,1meg)
r1 a 0 1k
.tran 100n 500n
.print tran v(a)
.end
