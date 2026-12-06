* connect2_two_globals_used: .connect vdd vss in a subckt that uses both: joined at the top?
.global vdd vss
vsup vdd 0 2
rss vss 0 1k
.subckt s a
.connect vdd vss
rv vdd a 1meg
rs vss a 1meg
.ends
x1 out s
r2 out 0 1k
.option node
.op
.end
