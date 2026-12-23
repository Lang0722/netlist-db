* dc_local_param: a parameter that only a subckt has
.subckt s p w=1
r1 p 0 'w*1k'
.ends
v1 a 0 1
x1 a s
.dc w 1 2 1
.print dc i(v1)
.end
