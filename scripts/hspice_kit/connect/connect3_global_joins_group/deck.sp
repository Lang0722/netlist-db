* connect3_global_joins_group: in a subckt, .connect n m, then .connect vdd n: is the net the local n or the .global vdd
.global vdd
vsup vdd 0 2
.subckt s a
.connect n m
.connect vdd n
r1 n a 1k
r8 m 0 1meg
r9 vdd 0 1meg
.ends
x1 out s
r2 out 0 1k
.option node
.op
.end
