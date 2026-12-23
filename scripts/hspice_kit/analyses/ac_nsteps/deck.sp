* ac_nsteps: `nsteps=3 start=1k stop=100k`
v1 a 0 ac 1
r1 a b 1k
c1 b 0 1n
.ac nsteps=3 start=1k stop=100k
.print ac vm(b)
.end
