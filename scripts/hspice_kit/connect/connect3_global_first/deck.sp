* connect3_global_first: in a subckt, .connect vdd n (the .global name first): is n the .global vdd
.global vdd
vsup vdd 0 2
.subckt s a
.connect vdd n
r1 n a 1k
r9 vdd 0 1meg
.ends
x1 out s
r2 out 0 1k
.option node
.op
.end
