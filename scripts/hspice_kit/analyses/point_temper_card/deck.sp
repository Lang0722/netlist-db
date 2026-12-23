* point_temper_card: `temper` in a card
.model rmod r rsh='temper*10'
v1 a 0 1
r1 a 0 rmod l=10u w=10u
.dc temp 25 75 50
.print dc i(r1)
.end
