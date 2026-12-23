* ac_back: `.ac dec 1 1k 10`: the stop below the start
v1 a 0 ac 1
r1 a b 1k
c1 b 0 1n
.ac dec 1 1k 10
.print ac vm(b)
.end
