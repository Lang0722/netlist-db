* r_card_value_name: a card, a value, then a parameter as TC1: `rmod 2k k`
v1 a 0 1
.temp 125
.param k=0.004
.model rmod r
r1 a 0 rmod 2k k
.op
.end
