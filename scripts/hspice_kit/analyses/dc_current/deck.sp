* dc_current: a current source
i1 0 a 1m
r1 a 0 1k
.dc i1 1m 2m 1m
.print dc v(a)
.end
