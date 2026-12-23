* tran_undefined: a stop that no line defines
v1 a 0 1
r1 a 0 1k
.tran 1n nosuch
.print tran v(a)
.end
