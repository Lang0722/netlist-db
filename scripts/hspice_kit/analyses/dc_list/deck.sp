* dc_list: `list 1 2 3`, as PSpice has it
v1 a 0 1
r1 a 0 1k
.dc v1 list 1 2 3
.print dc v(a)
.end
