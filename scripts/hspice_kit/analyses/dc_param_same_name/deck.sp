* dc_param_same_name: a parameter of a sweep, and a parameter of a subckt with its name
.option parhier=local
.param w=1
.subckt s p w=9
r1 p 0 'w*1k'
.ends
v1 a 0 1
x1 a s
x2 a s w=5
.dc w 1 2 1
.print dc i(x1.r1) i(x2.r1)
.end
