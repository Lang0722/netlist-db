* connect_two_globals: .connect of two .global names in a subckt: are they one net at every level
.option node
.global vdd vss
vsup vdd 0 2
rss vss 0 1k
.subckt s a
.connect vdd vss
r1 a 0 1k
.ends
x1 out s
r2 out 0 1k
.op
.end
