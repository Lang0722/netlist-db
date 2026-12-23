* dc_param_card: a parameter of a sweep that a card reads
.param k=1
.model rmod r rsh='k*100'
v1 a 0 1
r1 a 0 rmod l=10u w=1u
.dc k 1 2 1
.print dc i(r1)
.end
