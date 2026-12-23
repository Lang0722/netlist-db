* r_card_name_name: a card, a parameter as the value, then one as TC1: `rmod rval k`
v1 a 0 1
.temp 125
.param rval=2k k=0.004
.model rmod r
r1 a 0 rmod rval k
.op
.end
