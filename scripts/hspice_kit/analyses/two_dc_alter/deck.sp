* two_dc_alter: a `.dc` line in the deck and one in the `.alter` block
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.dc v1 0 1 1
.print dc v(a)
.alter
.dc v1 5 6 1
.end
