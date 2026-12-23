* point_first_chain: the start of `q` reads `k`, and `k` comes after it
v1 a 0 1
r1 a 0 'q*1k+1k'
.dc q 'k*2' 8 1
.tran 1n 2n sweep k 3 4 1
.op
.print dc i(r1)
.end
