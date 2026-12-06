* connect2_global_used: .connect n vdd in a subckt whose elements use the .global vdd
.global vdd
vsup vdd 0 2
.subckt s a
.connect n vdd
r1 n a 1k
r9 vdd 0 1meg
.ends
x1 out s
r2 out 0 1k
.option node
.op
.end
