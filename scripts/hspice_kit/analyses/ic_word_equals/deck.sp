* ic_word_equals: a node with no `v()` and an `=`, `n=0.1`
v1 a 0 1
r1 a n 1k
r2 n 0 1k
c1 n 0 1n
.ic n=0.1
.tran 1n 2n
.op
.print tran v(n)
.end
