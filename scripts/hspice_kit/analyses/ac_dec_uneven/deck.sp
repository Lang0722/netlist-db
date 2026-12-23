* ac_dec_uneven: `dec 2 1k 50k`: does the last point pass the stop value
v1 a 0 dc 0 ac 1
r1 a b 1k
c1 b 0 1p
.ac dec 2 1k 50k
.print ac vm(b)
.end
