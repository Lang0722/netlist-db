* name_escape_output: `.ic` and `.print` with `v(a\[1\])`
v1 k 0 1
r1 k a[1] 1k
r2 a[1] 0 1k
c1 a[1] 0 1n
.ic v(a\[1\])=0.1
.tran 1n 2n
.print tran v(a\[1\])
.end
