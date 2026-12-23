* dc_source: `source=v1 start=1 stop=2 step=1`
v1 a 0 1
r1 a 0 1k
.dc source=v1 start=1 stop=2 step=1
.print dc v(a)
.end
