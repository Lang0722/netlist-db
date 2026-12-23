* dc_source_value: a source of a sweep with a value that other lines read
.param k=1
v1 a 0 k
r1 a 0 'k*1k'
.dc v1 1 2 1
.print dc i(r1)
.end
