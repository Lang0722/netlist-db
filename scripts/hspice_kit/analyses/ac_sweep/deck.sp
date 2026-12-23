* ac_sweep: `.ac ... sweep k 1 3 1`
.param k=1
v1 a 0 ac 1
r1 a b 'k*1k'
c1 b 0 1n
.ac dec 1 100k 1meg sweep k 1 3 1
.print ac vm(b)
.end
