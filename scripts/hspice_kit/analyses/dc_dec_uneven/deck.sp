* dc_dec_uneven: `dec 3 1 50`: does the last point pass the stop value
v1 a 0 1
r1 a 0 1k
.dc v1 dec 3 1 50
.print dc v(a)
.end
