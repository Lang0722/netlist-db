* path_element_dot_later: two instances are named `x0.xa.xb`; only the second one has the device `r.b`
.subckt cella a
rc a 0 2k
r.b a 0 4k
.ends
.subckt cellb a
rc a 0 3k
.ends
.subckt mid a
xb a cella
.ends
.subckt wrap a
xa.xb a cellb
.ends
v1 a 0 12
x0 a wrap
x0.xa a mid
.dc v1 12 12 1
.print dc i(x0.xa.xb.r.b) i(x0.xa.xb.rc)
.end
