* point_undefined_card: a card reads it
.model rmod r rsh='k*100+100'
v1 a 0 1
r1 a 0 rmod l=10u w=1u
.dc k 1 2 1
.op
.print dc i(r1)
.end
