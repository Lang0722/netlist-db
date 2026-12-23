* dc_two_sweep: two variables with the word `sweep`
v1 a 0 1
v2 b 0 1
v3 c 0 1
r1 a 0 1k
r2 b 0 1k
r3 c 0 1k
.dc v1 1 2 1 sweep v2 5 6 1
.print dc v(a) v(b)
.end
