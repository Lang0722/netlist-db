* data_same_file_twice: a `.data` block in a file that is read twice
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.inc 'data.inc'
.inc 'data.inc'
.dc data=d1
.print dc i(r1)
.end
