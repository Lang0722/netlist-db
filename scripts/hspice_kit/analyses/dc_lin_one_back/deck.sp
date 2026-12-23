* dc_lin_one_back: `lin 1` from 2 to 1
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.dc v1 lin 1 2 1
.print dc v(a)
.end
